
namespace SiriAI {

constexpr size_t kProviderCount = 9;

struct ProviderMeta {
    SiriProvider id;
    PCWSTR cfgKey;
    PCWSTR shortName;
    PCWSTR displayName;
    PCWSTR defaultModel;
    PCWSTR host;
    PCWSTR path;
    PCWSTR webUrlTemplate;
    bool needsKey;
};

static constexpr ProviderMeta kProviders[kProviderCount] = {
    {SiriProvider::Gemini,     L"gemini",     L"Gemini",     L"Google Gemini",    L"gemini-3.8-flash",        L"generativelanguage.googleapis.com", L"/v1beta/models/",             L"https://gemini.google.com/app",          true},
    {SiriProvider::OpenAI,     L"openai",     L"ChatGPT",    L"OpenAI ChatGPT",   L"gpt-6-luna",              L"api.openai.com",                    L"/v1/chat/completions",        L"https://chatgpt.com/?q={q}",             true},
    {SiriProvider::Claude,     L"claude",     L"Claude",     L"Anthropic Claude", L"claude-sonnet-5-5",       L"api.anthropic.com",                 L"/v1/messages",                L"https://claude.ai/new?q={q}",            true},
    {SiriProvider::Groq,       L"groq",       L"Groq",       L"Groq Fast AI",     L"openai/gpt-oss-20b",      L"api.groq.com",                      L"/openai/v1/chat/completions", L"https://console.groq.com/playground",    true},
    {SiriProvider::Perplexity, L"perplexity", L"Perplexity", L"Perplexity Sonar", L"perplexity/sonar",        L"api.perplexity.ai",                 L"/v1/agent",                   L"https://www.perplexity.ai/search?q={q}", true},
    {SiriProvider::DeepSeek,   L"deepseek",   L"DeepSeek",   L"DeepSeek V4",      L"deepseek-flash",          L"api.deepseek.com",                  L"/v1/chat/completions",        L"https://chat.deepseek.com",              true},
    {SiriProvider::OpenRouter, L"openrouter", L"OpenRouter", L"OpenRouter",       L"google/gemini-3.8-flash", L"openrouter.ai",                     L"/api/v1/chat/completions",    L"https://openrouter.ai/chat",             true},
    {SiriProvider::Ollama,     L"ollama",     L"Ollama",     L"Ollama (Local)",   L"llama3.2",                L"127.0.0.1",                         L"/v1/chat/completions",        L"",                                       false},
    {SiriProvider::Custom,     L"custom",     L"Custom",     L"Custom AI Model",  L"local-model",             L"127.0.0.1",                         L"/v1/chat/completions",        L"",                                       false},
};

ProviderMeta const& GetMeta(SiriProvider p) {
    size_t idx = (size_t)p;
    return kProviders[idx < kProviderCount ? idx : 0];
}

std::wstring ActiveModelFor(SiriProvider p) {
    if (!g_settings.siriCustomModel.empty()) return g_settings.siriCustomModel;
    return GetMeta(p).defaultModel;
}

// ---- DPAPI Encrypted Key Vault (%LOCALAPPDATA%\MacShell\siri_keys.bin) ----
struct DpapiBlob {
    DWORD cbData;
    BYTE* pbData;
};

using CryptProtectData_t = BOOL(WINAPI*)(DpapiBlob*, LPCWSTR, DpapiBlob*, PVOID, PVOID, DWORD, DpapiBlob*);
using CryptUnprotectData_t = BOOL(WINAPI*)(DpapiBlob*, LPWSTR*, DpapiBlob*, PVOID, PVOID, DWORD, DpapiBlob*);

std::mutex g_keyVaultMutex;
std::unordered_map<std::wstring, std::wstring> g_keyVault;
bool g_keyVaultLoaded = false;

std::wstring KeyVaultPath() {
    return ConfigDirPath() + L"\\siri_keys.bin";
}

bool LoadDpapiFns(CryptProtectData_t& outProt, CryptUnprotectData_t& outUnprot) {
    static HMODULE hCrypt = LoadLibraryExW(L"crypt32.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!hCrypt) return false;
    outProt = (CryptProtectData_t)GetProcAddress(hCrypt, "CryptProtectData");
    outUnprot = (CryptUnprotectData_t)GetProcAddress(hCrypt, "CryptUnprotectData");
    return outProt && outUnprot;
}

void EnsureKeyVaultLoadedLocked() {
    if (g_keyVaultLoaded) return;
    g_keyVaultLoaded = true;
    g_keyVault.clear();
    HANDLE h = CreateFileW(KeyVaultPath().c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    LARGE_INTEGER fsz{};
    if (!GetFileSizeEx(h, &fsz) || fsz.QuadPart <= 0 || fsz.QuadPart > (1 << 20)) {
        CloseHandle(h);
        return;
    }
    std::vector<BYTE> cipher((size_t)fsz.QuadPart);
    DWORD rd = 0;
    BOOL ok = ReadFile(h, cipher.data(), (DWORD)cipher.size(), &rd, nullptr) && rd == cipher.size();
    CloseHandle(h);
    if (!ok) return;

    CryptProtectData_t pProt = nullptr;
    CryptUnprotectData_t pUnprot = nullptr;
    if (!LoadDpapiFns(pProt, pUnprot)) return;

    DpapiBlob inB{(DWORD)cipher.size(), cipher.data()};
    DpapiBlob outB{};
    if (!pUnprot(&inB, nullptr, nullptr, nullptr, nullptr, 0x01, &outB)) return;
    std::string plain((char const*)outB.pbData, outB.cbData);
    SecureZeroMemory(outB.pbData, outB.cbData);
    LocalFree(outB.pbData);

    std::wstring w = Utf8ToWide(plain);
    if (!plain.empty()) SecureZeroMemory(plain.data(), plain.size());
    size_t pos = 0;
    while (pos < w.size()) {
        size_t eol = w.find(L'\n', pos);
        if (eol == std::wstring::npos) eol = w.size();
        std::wstring line = w.substr(pos, eol - pos);
        if (!line.empty() && line.back() == L'\r') line.pop_back();
        size_t eq = line.find(L'=');
        if (eq != std::wstring::npos && eq > 0 && eq + 1 < line.size()) {
            g_keyVault[line.substr(0, eq)] = line.substr(eq + 1);
        }
        if (!line.empty()) SecureZeroMemory(line.data(), line.size() * sizeof(wchar_t));
        pos = eol + 1;
    }
    if (!w.empty()) SecureZeroMemory(w.data(), w.size() * sizeof(wchar_t));
}

bool SaveKeyVaultLocked() {
    CryptProtectData_t pProt = nullptr;
    CryptUnprotectData_t pUnprot = nullptr;
    if (!LoadDpapiFns(pProt, pUnprot)) return false;

    std::wstring flat;
    for (auto const& [k, v] : g_keyVault) {
        if (k.empty() || v.empty()) continue;
        flat += k + L"=" + v + L"\n";
    }
    std::string utf8 = WideToUtf8(flat);
    if (!flat.empty()) SecureZeroMemory(flat.data(), flat.size() * sizeof(wchar_t));
    if (utf8.empty()) {
        DeleteFileW(KeyVaultPath().c_str());
        return true;
    }
    DpapiBlob inB{(DWORD)utf8.size(), (BYTE*)utf8.data()};
    DpapiBlob outB{};
    BOOL protOk = pProt(&inB, L"MacShellSiriVault", nullptr, nullptr, nullptr, 0x01, &outB);
    SecureZeroMemory(utf8.data(), utf8.size());
    if (!protOk) {
        return false;
    }
    CreateDirectoryW(ConfigDirPath().c_str(), nullptr);
    std::wstring tmp = KeyVaultPath() + L".tmp";
    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    bool ok = false;
    if (h != INVALID_HANDLE_VALUE) {
        DWORD wr = 0;
        ok = WriteFile(h, outB.pbData, outB.cbData, &wr, nullptr) && wr == outB.cbData;
        CloseHandle(h);
    }
    LocalFree(outB.pbData);
    if (!ok) { DeleteFileW(tmp.c_str()); return false; }
    return MoveFileExW(tmp.c_str(), KeyVaultPath().c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
}

std::wstring GetStoredApiKey(std::wstring const& slotKey) {
    std::lock_guard lock(g_keyVaultMutex);
    EnsureKeyVaultLoadedLocked();
    auto it = g_keyVault.find(slotKey);
    return (it != g_keyVault.end()) ? it->second : std::wstring();
}

bool SetStoredApiKey(std::wstring const& slotKey, std::wstring key) {
    while (!key.empty() && (iswspace(key.front()) || key.front() == L'"')) key.erase(key.begin());
    while (!key.empty() && (iswspace(key.back()) || key.back() == L'"')) key.pop_back();
    std::lock_guard lock(g_keyVaultMutex);
    EnsureKeyVaultLoadedLocked();
    if (key.empty()) g_keyVault.erase(slotKey);
    else g_keyVault[slotKey] = std::move(key);
    return SaveKeyVaultLocked();
}

std::wstring DescribeSavedKeys() {
    std::lock_guard lock(g_keyVaultMutex);
    EnsureKeyVaultLoadedLocked();
    std::wstring list;
    for (auto const& pm : kProviders) {
        if (g_keyVault.count(pm.cfgKey)) {
            if (!list.empty()) list += L", ";
            list += pm.shortName;
        }
    }
    if (g_keyVault.count(L"stt")) {
        if (!list.empty()) list += L", ";
        list += L"Voice STT";
    }
    return list;
}

void WipeKeyVaultInMemory() {
    std::lock_guard lock(g_keyVaultMutex);
    for (auto& kv : g_keyVault) {
        if (!kv.second.empty()) {
            SecureZeroMemory(kv.second.data(), kv.second.size() * sizeof(wchar_t));
        }
    }
    g_keyVault.clear();
    g_keyVaultLoaded = false;
}

// ---- Minimal Zero-Dependency JSON Escape & Extractor ----
std::string JsonEscapeUtf8(std::string const& s) {
    std::string out;
    out.reserve(s.size() + 16);
    for (unsigned char c : s) {
        switch (c) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8]{};
                    sprintf_s(buf, "\\u%04x", (unsigned)c);
                    out += buf;
                } else {
                    out.push_back((char)c);
                }
        }
    }
    return out;
}

bool ParseJsonStringAt(std::string const& json, size_t openQuote, std::string& out, size_t& endPos) {
    if (openQuote >= json.size() || json[openQuote] != '"') return false;
    out.clear();
    size_t i = openQuote + 1;
    while (i < json.size()) {
        char c = json[i++];
        if (c == '"') { endPos = i; return true; }
        if (c == '\\' && i < json.size()) {
            char e = json[i++];
            switch (e) {
                case '"':  out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/':  out.push_back('/'); break;
                case 'b':  out.push_back('\b'); break;
                case 'f':  out.push_back('\f'); break;
                case 'n':  out.push_back('\n'); break;
                case 'r':  out.push_back('\r'); break;
                case 't':  out.push_back('\t'); break;
                case 'u':
                    if (i + 4 <= json.size()) {
                        unsigned cp = 0;
                        for (int k = 0; k < 4; ++k) {
                            char h = json[i + k];
                            cp <<= 4;
                            if (h >= '0' && h <= '9') cp |= (unsigned)(h - '0');
                            else if (h >= 'a' && h <= 'f') cp |= (unsigned)(h - 'a' + 10);
                            else if (h >= 'A' && h <= 'F') cp |= (unsigned)(h - 'A' + 10);
                        }
                        i += 4;
                        if (cp >= 0xD800 && cp <= 0xDBFF && i + 6 <= json.size() &&
                            json[i] == '\\' && json[i + 1] == 'u') {
                            unsigned low = 0;
                            for (int k = 0; k < 4; ++k) {
                                char h = json[i + 2 + k];
                                low <<= 4;
                                if (h >= '0' && h <= '9') low |= (unsigned)(h - '0');
                                else if (h >= 'a' && h <= 'f') low |= (unsigned)(h - 'a' + 10);
                                else if (h >= 'A' && h <= 'F') low |= (unsigned)(h - 'A' + 10);
                            }
                            if (low >= 0xDC00 && low <= 0xDFFF) {
                                cp = 0x10000 + (((cp - 0xD800) << 10) | (low - 0xDC00));
                                i += 6;
                            }
                        }
                        if (cp < 0x80) out.push_back((char)cp);
                        else if (cp < 0x800) {
                            out.push_back((char)(0xC0 | (cp >> 6)));
                            out.push_back((char)(0x80 | (cp & 0x3F)));
                        } else if (cp < 0x10000) {
                            out.push_back((char)(0xE0 | (cp >> 12)));
                            out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
                            out.push_back((char)(0x80 | (cp & 0x3F)));
                        } else {
                            out.push_back((char)(0xF0 | (cp >> 18)));
                            out.push_back((char)(0x80 | ((cp >> 12) & 0x3F)));
                            out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
                            out.push_back((char)(0x80 | (cp & 0x3F)));
                        }
                    }
                    break;
                default: out.push_back(e); break;
            }
        } else {
            out.push_back(c);
        }
    }
    return false;
}

bool ExtractJsonStringField(std::string const& json, std::string const& fieldName,
                            size_t startFrom, std::string& outVal, size_t* outAfter = nullptr) {
    std::string needle = "\"" + fieldName + "\"";
    size_t pos = startFrom;
    while (pos < json.size()) {
        size_t hit = json.find(needle, pos);
        if (hit == std::string::npos) return false;
        size_t p = hit + needle.size();
        while (p < json.size() && (json[p] == ' ' || json[p] == '\t' || json[p] == '\r' || json[p] == '\n')) p++;
        if (p < json.size() && json[p] == ':') {
            p++;
            while (p < json.size() && (json[p] == ' ' || json[p] == '\t' || json[p] == '\r' || json[p] == '\n')) p++;
            if (p < json.size() && json[p] == '"') {
                size_t endP = 0;
                if (ParseJsonStringAt(json, p, outVal, endP)) {
                    if (outAfter) *outAfter = endP;
                    return true;
                }
            }
        }
        pos = hit + needle.size();
    }
    return false;
}

// ---- Dynamic WinHTTP Client (zero static import — loaded only inside explorer.exe) ----
using HInet = PVOID;
using WinHttpOpen_t = HInet(WINAPI*)(LPCWSTR, DWORD, LPCWSTR, LPCWSTR, DWORD);
using WinHttpConnect_t = HInet(WINAPI*)(HInet, LPCWSTR, WORD, DWORD);
using WinHttpOpenRequest_t = HInet(WINAPI*)(HInet, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR*, DWORD);
using WinHttpAddRequestHeaders_t = BOOL(WINAPI*)(HInet, LPCWSTR, DWORD, DWORD);
using WinHttpSendRequest_t = BOOL(WINAPI*)(HInet, LPCWSTR, DWORD, LPVOID, DWORD, DWORD, DWORD_PTR);
using WinHttpReceiveResponse_t = BOOL(WINAPI*)(HInet, LPVOID);
using WinHttpQueryHeaders_t = BOOL(WINAPI*)(HInet, DWORD, LPCWSTR, LPVOID, LPDWORD, LPDWORD);
using WinHttpQueryDataAvailable_t = BOOL(WINAPI*)(HInet, LPDWORD);
using WinHttpReadData_t = BOOL(WINAPI*)(HInet, LPVOID, DWORD, LPDWORD);
using WinHttpCloseHandle_t = BOOL(WINAPI*)(HInet);
using WinHttpSetTimeouts_t = BOOL(WINAPI*)(HInet, int, int, int, int);
using WinHttpSetOption_t = BOOL(WINAPI*)(HInet, DWORD, LPVOID, DWORD);
using WinHttpWsUpgrade_t = HInet(WINAPI*)(HInet, DWORD_PTR);
using WinHttpWsSend_t = DWORD(WINAPI*)(HInet, DWORD, PVOID, DWORD);
using WinHttpWsRecv_t = DWORD(WINAPI*)(HInet, PVOID, DWORD, DWORD*, DWORD*);
using WinHttpWsClose_t = DWORD(WINAPI*)(HInet, USHORT, PVOID, DWORD);
using WinHttpWsShutdown_t = DWORD(WINAPI*)(HInet, USHORT, PVOID, DWORD);

struct WinHttpApi {
    HMODULE mod = nullptr;
    WinHttpOpen_t Open = nullptr;
    WinHttpConnect_t Connect = nullptr;
    WinHttpOpenRequest_t OpenRequest = nullptr;
    WinHttpAddRequestHeaders_t AddHeaders = nullptr;
    WinHttpSendRequest_t SendRequest = nullptr;
    WinHttpReceiveResponse_t ReceiveResponse = nullptr;
    WinHttpQueryHeaders_t QueryHeaders = nullptr;
    WinHttpQueryDataAvailable_t QueryAvail = nullptr;
    WinHttpReadData_t ReadData = nullptr;
    WinHttpCloseHandle_t CloseHandle = nullptr;
    WinHttpSetTimeouts_t SetTimeouts = nullptr;
    WinHttpSetOption_t SetOption = nullptr;
    WinHttpWsUpgrade_t WsUpgrade = nullptr;
    WinHttpWsSend_t WsSend = nullptr;
    WinHttpWsRecv_t WsRecv = nullptr;
    WinHttpWsClose_t WsClose = nullptr;
    WinHttpWsShutdown_t WsShutdown = nullptr;
    bool ok = false;
    bool wsOk = false;
};

WinHttpApi const& GetWinHttp() {
    static WinHttpApi api = [] {
        WinHttpApi a{};
        a.mod = LoadLibraryExW(L"winhttp.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!a.mod) return a;
        a.Open = (WinHttpOpen_t)GetProcAddress(a.mod, "WinHttpOpen");
        a.Connect = (WinHttpConnect_t)GetProcAddress(a.mod, "WinHttpConnect");
        a.OpenRequest = (WinHttpOpenRequest_t)GetProcAddress(a.mod, "WinHttpOpenRequest");
        a.AddHeaders = (WinHttpAddRequestHeaders_t)GetProcAddress(a.mod, "WinHttpAddRequestHeaders");
        a.SendRequest = (WinHttpSendRequest_t)GetProcAddress(a.mod, "WinHttpSendRequest");
        a.ReceiveResponse = (WinHttpReceiveResponse_t)GetProcAddress(a.mod, "WinHttpReceiveResponse");
        a.QueryHeaders = (WinHttpQueryHeaders_t)GetProcAddress(a.mod, "WinHttpQueryHeaders");
        a.QueryAvail = (WinHttpQueryDataAvailable_t)GetProcAddress(a.mod, "WinHttpQueryDataAvailable");
        a.ReadData = (WinHttpReadData_t)GetProcAddress(a.mod, "WinHttpReadData");
        a.CloseHandle = (WinHttpCloseHandle_t)GetProcAddress(a.mod, "WinHttpCloseHandle");
        a.SetTimeouts = (WinHttpSetTimeouts_t)GetProcAddress(a.mod, "WinHttpSetTimeouts");
        a.SetOption = (WinHttpSetOption_t)GetProcAddress(a.mod, "WinHttpSetOption");
        a.WsUpgrade = (WinHttpWsUpgrade_t)GetProcAddress(a.mod, "WinHttpWebSocketCompleteUpgrade");
        a.WsSend = (WinHttpWsSend_t)GetProcAddress(a.mod, "WinHttpWebSocketSend");
        a.WsRecv = (WinHttpWsRecv_t)GetProcAddress(a.mod, "WinHttpWebSocketReceive");
        a.WsClose = (WinHttpWsClose_t)GetProcAddress(a.mod, "WinHttpWebSocketClose");
        a.WsShutdown = (WinHttpWsShutdown_t)GetProcAddress(a.mod, "WinHttpWebSocketShutdown");
        a.ok = a.Open && a.Connect && a.OpenRequest && a.AddHeaders && a.SendRequest &&
               a.ReceiveResponse && a.QueryHeaders && a.QueryAvail && a.ReadData && a.CloseHandle;
        a.wsOk = a.ok && a.SetOption && a.WsUpgrade && a.WsSend && a.WsRecv && a.WsClose;
        return a;
    }();
    return api;
}

bool HttpPostBytes(std::wstring const& host, WORD port, bool https, std::wstring const& path,
                   std::wstring const& extraHeaders, void const* body, DWORD bodyLen,
                   DWORD& outStatus, std::string& outResp, DWORD* outWinErr = nullptr) {
    outStatus = 0;
    outResp.clear();
    if (outWinErr) *outWinErr = 0;
    auto const& wh = GetWinHttp();
    if (!wh.ok) return false;
    // Try Automatic Proxy -> Default Proxy -> Direct (No Proxy), matching HttpGetFullUrl so Windows WPAD/VPN proxy hiccups never cause false Network Errors!
    constexpr DWORD kProxyModes[3] = {4u, 0u, 1u};
    DWORD lastErr = 0;
    for (int pm = 0; pm < 3; ++pm) {
        if (g_unloading) return false;
        HInet sess = wh.Open(L"MacShell/1.9", kProxyModes[pm], nullptr, nullptr, 0);
        if (!sess) { lastErr = GetLastError(); continue; }
        if (wh.SetTimeouts) wh.SetTimeouts(sess, 6000, 12000, 30000, 75000);
        if (https && wh.SetOption) {
            DWORD secProts = 0x00000800u | 0x00002000u; // TLS 1.2 + TLS 1.3
            if (!wh.SetOption(sess, 84 /*WINHTTP_OPTION_SECURE_PROTOCOLS*/, &secProts, sizeof(secProts))) {
                secProts = 0x00000800u; // TLS 1.2 fallback
                wh.SetOption(sess, 84, &secProts, sizeof(secProts));
            }
        }
        HInet conn = wh.Connect(sess, host.c_str(), port, 0);
        HInet req = conn ? wh.OpenRequest(conn, L"POST", path.c_str(), nullptr, nullptr, nullptr,
                                          https ? 0x00800000u : 0u)
                         : nullptr;
        bool ok = false;
        if (req) {
            if (!extraHeaders.empty()) {
                wh.AddHeaders(req, extraHeaders.c_str(), (DWORD)-1, 0x20000000u);
            }
            if (wh.SendRequest(req, nullptr, 0, const_cast<void*>(body), bodyLen, bodyLen, 0) &&
                wh.ReceiveResponse(req, nullptr)) {
                DWORD stSz = sizeof(outStatus);
                wh.QueryHeaders(req, 19 | 0x20000000u, nullptr, &outStatus, &stSz, nullptr);
                DWORD avail = 0;
                while (!g_unloading && wh.QueryAvail(req, &avail) && avail > 0 && outResp.size() < (16 << 20)) {
                    size_t prev = outResp.size();
                    outResp.resize(prev + avail);
                    DWORD got = 0;
                    if (!wh.ReadData(req, outResp.data() + prev, avail, &got) || got == 0) {
                        outResp.resize(prev);
                        break;
                    }
                    outResp.resize(prev + got);
                }
                ok = true;
            } else {
                lastErr = GetLastError();
            }
            wh.CloseHandle(req);
        } else {
            lastErr = GetLastError();
        }
        if (conn) wh.CloseHandle(conn);
        wh.CloseHandle(sess);
        if (ok) return true;
        outResp.clear();
        outStatus = 0;
    }
    if (outWinErr) *outWinErr = lastErr;
    return false;
}

// Pure URL splitter + dynamic WinHTTP GET with 3-proxy fallback (zero static winhttp.lib!)
bool ParseFullUrl(std::wstring const& fullUrl, std::wstring& outHost, WORD& outPort,
                  bool& outHttps, std::wstring& outPath) {
    outHttps = true;
    outPort = 443;
    std::wstring u = fullUrl;
    if (u.rfind(L"https://", 0) == 0) { u = u.substr(8); outHttps = true; outPort = 443; }
    else if (u.rfind(L"http://", 0) == 0) { u = u.substr(7); outHttps = false; outPort = 80; }
    else return false;
    size_t sl = u.find(L'/');
    std::wstring hostPart = (sl == std::wstring::npos) ? u : u.substr(0, sl);
    outPath = (sl == std::wstring::npos) ? L"/" : u.substr(sl);
    size_t col = hostPart.rfind(L':');
    if (col != std::wstring::npos) {
        int p = _wtoi(hostPart.substr(col + 1).c_str());
        if (p > 0 && p <= 65535) outPort = (WORD)p;
        hostPart.resize(col);
    }
    outHost = hostPart;
    return !outHost.empty();
}

std::string HttpGetFullUrl(std::wstring const& fullUrl, bool browserUa = false) {
    auto const& wh = GetWinHttp();
    if (!wh.ok) return {};
    std::wstring host, path;
    WORD port = 443;
    bool https = true;
    if (!ParseFullUrl(fullUrl, host, port, https, path)) return {};
    constexpr DWORD kProxyModes[3] = {4u, 0u, 1u}; // AUTOMATIC_PROXY -> DEFAULT_PROXY -> NO_PROXY
    for (int pm = 0; pm < 3; ++pm) {
        if (g_unloading) return {};
        PCWSTR ua = browserUa
                        ? L"Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/131.0.0.0 Safari/537.36"
                        : L"MacShell/1.9 (https://github.com/LineSpyLabs/MacShell)";
        HInet sess = wh.Open(ua, kProxyModes[pm], nullptr, nullptr, 0);
        if (!sess) continue;
        if (wh.SetTimeouts) wh.SetTimeouts(sess, 4500, 5000, 8000, 12000);
        if (https && wh.SetOption) {
            DWORD secProts = 0x00000800u | 0x00002000u; // TLS 1.2 + TLS 1.3
            if (!wh.SetOption(sess, 84 /*WINHTTP_OPTION_SECURE_PROTOCOLS*/, &secProts, sizeof(secProts))) {
                secProts = 0x00000800u; // TLS 1.2 fallback
                wh.SetOption(sess, 84, &secProts, sizeof(secProts));
            }
        }
        std::string resp;
        bool answered = false;
        HInet conn = wh.Connect(sess, host.c_str(), port, 0);
        HInet req = conn ? wh.OpenRequest(conn, L"GET", path.c_str(), nullptr, nullptr, nullptr,
                                          https ? 0x00800000u : 0u)
                         : nullptr;
        if (req) {
            PCWSTR extraHdr = browserUa ? L"Accept-Language: en-US,en;q=0.9\r\n" : nullptr;
            if (wh.SendRequest(req, extraHdr, extraHdr ? (DWORD)-1L : 0, nullptr, 0, 0, 0) &&
                wh.ReceiveResponse(req, nullptr)) {
                answered = true;
                DWORD st = 0, stSz = sizeof(st);
                wh.QueryHeaders(req, 19 | 0x20000000u, nullptr, &st, &stSz, nullptr);
                DWORD avail = 0;
                while (!g_unloading && wh.QueryAvail(req, &avail) && avail > 0 && resp.size() < (2u << 20)) {
                    size_t prev = resp.size();
                    resp.resize(prev + avail);
                    DWORD got = 0;
                    if (!wh.ReadData(req, resp.data() + prev, avail, &got) || got == 0) {
                        resp.resize(prev);
                        break;
                    }
                    resp.resize(prev + got);
                }
                if (st < 200 || st >= 300) resp.clear();
            }
            wh.CloseHandle(req);
        }
        if (conn) wh.CloseHandle(conn);
        wh.CloseHandle(sess);
        if (answered) return resp;
    }
    return {};
}

std::wstring UrlEncodePercentUtf8(std::wstring const& w) {
    std::string u8 = WideToUtf8(w);
    std::wstring out;
    out.reserve(u8.size() * 3);
    static const wchar_t kHex[] = L"0123456789ABCDEF";
    for (unsigned char c : u8) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back((wchar_t)c);
        } else if (c == ' ') {
            out += L"%20";
        } else {
            out.push_back(L'%');
            out.push_back(kHex[c >> 4]);
            out.push_back(kHex[c & 15]);
        }
    }
    return out;
}

double ExtractJsonNumberField(std::string const& json, char const* key, size_t from = 0) {
    std::string pat = std::string("\"") + key + "\":";
    size_t pos = json.find(pat, from);
    if (pos == std::string::npos) return NAN;
    pos += pat.size();
    while (pos < json.size() && (json[pos] == ' ' || json[pos] == '[')) ++pos;
    return std::strtod(json.c_str() + pos, nullptr);
}

bool ExtractJsonStringScoped(std::string const& json, char const* key, size_t from, size_t limit, std::wstring& outW) {
    outW.clear();
    std::string pat = std::string("\"") + key + "\"";
    size_t pos = json.find(pat, from);
    if (pos == std::string::npos || pos >= limit) return false;
    pos = json.find(':', pos + pat.size());
    if (pos == std::string::npos || pos >= limit) return false;
    ++pos;
    while (pos < json.size() && pos < limit && (json[pos] == ' ' || json[pos] == '\t' || json[pos] == '\r' || json[pos] == '\n')) ++pos;
    if (pos >= json.size() || pos >= limit || json[pos] != '"') return false;
    std::string raw;
    size_t endP = 0;
    if (!ParseJsonStringAt(json, pos, raw, endP) || endP > limit) return false;
    outW = Utf8ToWide(raw);
    return true;
}

std::wstring WmoWeatherCondition(int code) {
    if (code == 0) return L"Clear Sky";
    if (code <= 3) return L"Partly Cloudy";
    if (code == 45 || code == 48) return L"Foggy";
    if (code >= 51 && code <= 57) return L"Drizzle";
    if (code >= 61 && code <= 67) return L"Rain";
    if (code >= 71 && code <= 77) return L"Snow";
    if (code >= 80 && code <= 82) return L"Rain Showers";
    if (code >= 95) return L"Thunderstorm";
    return L"Cloudy";
}

enum class WebCardKind { Article = 0, Image = 1, Video = 2 };

struct WebResultCard {
    WebCardKind kind = WebCardKind::Article;
    std::wstring title;
    std::wstring source;
    std::wstring badge;      // e.g. video duration "3:45"
    std::wstring url;
    std::wstring thumbUrl;
    std::wstring fullImgUrl; // larger image for in-card lightbox
    BYTE c1[3]{201, 120, 52};
    BYTE c2[3]{43, 22, 10};
    int imgW = 0, imgH = 0;
    std::vector<BYTE> pixels; // 32-bit premultiplied BGRA for GDI+
};

struct WeatherCardData {
    bool active = false;
    std::wstring place;
    std::wstring condition;
    double tempC = 0.0, hiC = 0.0, loC = 0.0, windKmh = 0.0;
};

struct WebEnrichResult {
    std::wstring summary;
    std::vector<WebResultCard> cards;
    WeatherCardData weather;
};

bool DecodeWebImageWic(std::string const& bytes, int maxW, int maxH,
                       std::vector<BYTE>& outPx, int& outW, int& outH) {
    outPx.clear();
    outW = outH = 0;
    if (bytes.size() < 16) return false;
    winrt::com_ptr<IWICImagingFactory> wic;
    winrt::com_ptr<IWICStream> stream;
    winrt::com_ptr<IWICBitmapDecoder> dec;
    winrt::com_ptr<IWICBitmapFrameDecode> frame;
    if (FAILED(CoCreateInstance(kWICImagingFactoryId, nullptr, CLSCTX_INPROC_SERVER,
                                kIWICImagingFactoryId, wic.put_void())) ||
        FAILED(wic->CreateStream(stream.put())) ||
        FAILED(stream->InitializeFromMemory((BYTE*)bytes.data(), (DWORD)bytes.size())) ||
        FAILED(wic->CreateDecoderFromStream(stream.get(), nullptr, WICDecodeMetadataCacheOnDemand, dec.put())) ||
        FAILED(dec->GetFrame(0, frame.put()))) {
        return false;
    }
    UINT w = 0, h = 0;
    frame->GetSize(&w, &h);
    if (!w || !h) return false;
    float sc = std::min((float)maxW / (float)w, (float)maxH / (float)h);
    UINT tw = std::max(1u, (UINT)std::lround(w * sc));
    UINT th = std::max(1u, (UINT)std::lround(h * sc));
    winrt::com_ptr<IWICBitmapScaler> scaler;
    winrt::com_ptr<IWICFormatConverter> conv;
    if (FAILED(wic->CreateBitmapScaler(scaler.put())) ||
        FAILED(scaler->Initialize(frame.get(), tw, th, WICBitmapInterpolationModeFant)) ||
        FAILED(wic->CreateFormatConverter(conv.put())) ||
        FAILED(conv->Initialize(scaler.get(), kWICPixelFormat32bppPBGRA,
                                WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) {
        return false;
    }
    outPx.resize((size_t)tw * th * 4);
    if (FAILED(conv->CopyPixels(nullptr, tw * 4, (UINT)outPx.size(), outPx.data()))) {
        outPx.clear();
        return false;
    }
    outW = (int)tw;
    outH = (int)th;
    return true;
}

WebEnrichResult FetchWebAndWeather(std::wstring const& prompt, bool hasPrevCards = false, bool allowAutoWiki = true) {
    WebEnrichResult out;
    HRESULT hrCo = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    std::wstring lo = LowerCaseStr(prompt);
    try {
        // 1. Live Open-Meteo Weather
        if (lo.find(L"weather") != std::wstring::npos ||
            lo.find(L"clima") != std::wstring::npos ||
            lo.find(L"temperature") != std::wstring::npos) {
            std::wstring city = g_settings.weatherCity.empty() ? L"London" : g_settings.weatherCity;
            size_t inPos = lo.find(L" in ");
            if (inPos != std::wstring::npos && inPos + 4 < prompt.size()) {
                city = prompt.substr(inPos + 4);
                while (!city.empty() && (city.back() == L'?' || city.back() == L'.' || iswspace(city.back()))) city.pop_back();
            }
            std::string geo = HttpGetFullUrl(
                L"https://geocoding-api.open-meteo.com/v1/search?name=" + UrlEncodePercentUtf8(city) +
                L"&count=1&language=en&format=json");
            double lat = ExtractJsonNumberField(geo, "latitude");
            double lon = ExtractJsonNumberField(geo, "longitude");
            std::wstring place, country;
            ExtractJsonStringScoped(geo, "name", 0, geo.size(), place);
            ExtractJsonStringScoped(geo, "country", 0, geo.size(), country);
            if (std::isfinite(lat) && std::isfinite(lon)) {
                WCHAR url[320]{};
                swprintf_s(url,
                    L"https://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f"
                    L"&current=temperature_2m,weather_code,wind_speed_10m&daily=temperature_2m_max,temperature_2m_min"
                    L"&forecast_days=1&timezone=auto", lat, lon);
                std::string wx = HttpGetFullUrl(url);
                size_t curPos = wx.find("\"current\":");
                size_t dayPos = wx.find("\"daily\":");
                if (curPos != std::string::npos) {
                    double tC = ExtractJsonNumberField(wx, "temperature_2m", curPos);
                    double wCode = ExtractJsonNumberField(wx, "weather_code", curPos);
                    double wind = ExtractJsonNumberField(wx, "wind_speed_10m", curPos);
                    double hiC = dayPos != std::string::npos ? ExtractJsonNumberField(wx, "temperature_2m_max", dayPos) : tC + 3.0;
                    double loC = dayPos != std::string::npos ? ExtractJsonNumberField(wx, "temperature_2m_min", dayPos) : tC - 4.0;
                    if (std::isfinite(tC)) {
                        out.weather.active = true;
                        out.weather.place = (place.empty() ? city : place) + (country.empty() ? L"" : L", " + country);
                        out.weather.condition = WmoWeatherCondition(std::isfinite(wCode) ? (int)wCode : 0);
                        out.weather.tempC = tC;
                        out.weather.hiC = std::isfinite(hiC) ? hiC : tC + 3.0;
                        out.weather.loC = std::isfinite(loC) ? loC : tC - 4.0;
                        out.weather.windKmh = std::isfinite(wind) ? wind : 0.0;
                        WCHAR msg[256]{};
                        swprintf_s(msg, L"Right now in %ls: %ls, %.0f\u00B0C (H:%.0f\u00B0 L:%.0f\u00B0).",
                                   out.weather.place.c_str(), out.weather.condition.c_str(),
                                   tC, out.weather.hiC, out.weather.loC);
                        out.summary = msg;
                    }
                }
            }
        }

        // 2. Smart Intent Routing: Image Gallery (Wikimedia Commons) / Playable Videos (YouTube) / Wikipedia
        if (!out.weather.active) {
            std::wstring q = prompt;
            while (!q.empty() && (q.back() == L'?' || q.back() == L'.' || q.back() == L'!' || iswspace(q.back()))) q.pop_back();
            std::wstring lq = LowerCaseStr(q);

            auto hasWord = [](std::wstring const& hay, std::wstring const& w) -> bool {
                size_t p = 0;
                while ((p = hay.find(w, p)) != std::wstring::npos) {
                    bool okL = (p == 0 || !iswalnum(hay[p - 1]));
                    bool okR = (p + w.size() >= hay.size() || !iswalnum(hay[p + w.size()]));
                    if (okL && okR) return true;
                    p += w.size();
                }
                return false;
            };

            // Skip irrelevant web cards for simple conversational greetings/small-talk
            bool isCasualChat = (lq == L"hi" || lq == L"hello" || lq == L"hey" || lq == L"yo" ||
                                 lq == L"hola" || lq == L"thanks" || lq == L"thank you" || lq == L"ok" ||
                                 lq == L"okay" || lq == L"bye" || lq == L"good morning" ||
                                 lq == L"good afternoon" || lq == L"good evening" || lq == L"good night" ||
                                 lq == L"how are you" || lq == L"whats up" || lq == L"what's up" ||
                                 lq == L"who are you" || lq == L"test");

            bool isMetaFollowUp =
                (lq.find(L"which one") != std::wstring::npos || lq.find(L"which video") != std::wstring::npos ||
                 lq.find(L"which photo") != std::wstring::npos || lq.find(L"which image") != std::wstring::npos ||
                 lq.find(L"which of") != std::wstring::npos || lq.find(L"which is") != std::wstring::npos ||
                 lq.find(L"you gave") != std::wstring::npos || lq.find(L"u gave") != std::wstring::npos ||
                 lq.find(L"you showed") != std::wstring::npos || lq.find(L"u showed") != std::wstring::npos ||
                 lq.find(L"you sent") != std::wstring::npos || lq.find(L"u sent") != std::wstring::npos ||
                 lq.find(L"those videos") != std::wstring::npos || lq.find(L"these videos") != std::wstring::npos ||
                 lq.find(L"those photos") != std::wstring::npos || lq.find(L"these photos") != std::wstring::npos ||
                 lq.find(L"that video") != std::wstring::npos || lq.find(L"this video") != std::wstring::npos ||
                 lq.find(L"that photo") != std::wstring::npos || lq.find(L"this photo") != std::wstring::npos ||
                 lq.find(L"that one") != std::wstring::npos || lq.find(L"one of them") != std::wstring::npos ||
                 lq.find(L"out of those") != std::wstring::npos || lq.find(L"from those") != std::wstring::npos ||
                 lq.find(L"above") != std::wstring::npos || lq.find(L"the first") != std::wstring::npos ||
                 lq.find(L"the second") != std::wstring::npos || lq.find(L"the third") != std::wstring::npos ||
                 lq.find(L"the fourth") != std::wstring::npos || lq.find(L"tell me more") != std::wstring::npos ||
                 lq.find(L"explain") != std::wstring::npos || lq.find(L"summar") != std::wstring::npos ||
                 lq.find(L"summeris") != std::wstring::npos || lq.find(L"summeriz") != std::wstring::npos ||
                 lq.find(L"summerish") != std::wstring::npos || lq.find(L"sumaris") != std::wstring::npos ||
                 lq.find(L"sumariz") != std::wstring::npos || lq.find(L"sumrish") != std::wstring::npos ||
                 lq.find(L"tldr") != std::wstring::npos || lq.find(L"tl;dr") != std::wstring::npos ||
                 lq.find(L"key points") != std::wstring::npos || lq.find(L"main points") != std::wstring::npos ||
                 lq.find(L"recap") != std::wstring::npos || lq.find(L"break it down") != std::wstring::npos ||
                 (hasPrevCards && (hasWord(lq, L"it") || hasWord(lq, L"this") || hasWord(lq, L"that") ||
                                   hasWord(lq, L"them") || hasWord(lq, L"those") || hasWord(lq, L"these") ||
                                   hasWord(lq, L"he") || hasWord(lq, L"she") || hasWord(lq, L"they") ||
                                   lq.find(L"the video") != std::wstring::npos || lq.find(L"the clip") != std::wstring::npos ||
                                   lq.find(L"the photo") != std::wstring::npos || lq.find(L"the image") != std::wstring::npos ||
                                   lq.find(L"ones") != std::wstring::npos ||
                                   lq.find(L"when was") != std::wstring::npos || lq.find(L"how old") != std::wstring::npos ||
                                   lq.find(L"who made") != std::wstring::npos || lq.find(L"wrong") != std::wstring::npos)));
            bool wantLatestVid = (hasWord(lq, L"latest") || hasWord(lq, L"newest") ||
                                  hasWord(lq, L"recent") || hasWord(lq, L"most recent"));

            bool wantVideo = !isCasualChat && !isMetaFollowUp &&
                             (hasWord(lq, L"video") || hasWord(lq, L"videos") ||
                              hasWord(lq, L"youtube") || hasWord(lq, L"watch") ||
                              hasWord(lq, L"trailer") || hasWord(lq, L"clip") ||
                              hasWord(lq, L"clips") || hasWord(lq, L"tutorial") ||
                              lq.rfind(L"play ", 0) == 0);
            bool wantImage = !isCasualChat && !isMetaFollowUp &&
                             (hasWord(lq, L"image") || hasWord(lq, L"images") || hasWord(lq, L"photo") ||
                              hasWord(lq, L"photos") || hasWord(lq, L"picture") || hasWord(lq, L"pictures") ||
                              hasWord(lq, L"pic") || hasWord(lq, L"pics") || hasWord(lq, L"wallpaper") ||
                              hasWord(lq, L"wallpapers"));

            auto stripMediaQuery = [&](std::wstring raw) -> std::wstring {
                static const std::unordered_set<std::wstring> kStopWords = {
                    L"show", L"me", L"find", L"give", L"get", L"search", L"for", L"look", L"up",
                    L"watch", L"play", L"some", L"a", L"an", L"the", L"of", L"on", L"and", L"or",
                    L"please", L"can", L"you", L"u", L"could", L"i", L"want", L"to", L"see",
                    L"latest", L"newest", L"recent", L"most", L"new", L"channel", L"from", L"by",
                    L"image", L"images", L"photo", L"photos", L"picture", L"pictures", L"pic", L"pics",
                    L"wallpaper", L"wallpapers", L"video", L"videos", L"clip", L"clips", L"youtube"
                };
                std::wstring outQ;
                size_t p = 0;
                while (p < raw.size()) {
                    while (p < raw.size() && (iswspace(raw[p]) || raw[p] == L',' || raw[p] == L'&')) ++p;
                    size_t stp = p;
                    while (p < raw.size() && !iswspace(raw[p]) && raw[p] != L',' && raw[p] != L'&') ++p;
                    if (p > stp) {
                        std::wstring tok = raw.substr(stp, p - stp);
                        if (!kStopWords.count(LowerCaseStr(tok))) {
                            if (!outQ.empty()) outQ += L' ';
                            outQ += tok;
                        }
                    }
                }
                return outQ.empty() ? raw : outQ;
            };

            static constexpr BYTE kPals[4][2][3] = {
                {{201, 120, 52}, {43, 22, 10}},
                {{28, 59, 107},  {77, 27, 61}},
                {{12, 21, 40},   {44, 72, 112}},
                {{36, 78, 66},   {14, 34, 32}}
            };

            if ((wantImage || wantVideo) && q.size() >= 2) {
                std::wstring mq = stripMediaQuery(q);
                auto detectExplicitCount = [&]() -> int {
                    for (size_t di = 0; di < lq.size(); ++di) {
                        if (lq[di] >= L'1' && lq[di] <= L'9' &&
                            (di == 0 || !iswalnum(lq[di - 1])) &&
                            (di + 1 >= lq.size() || !iswalnum(lq[di + 1]))) {
                            return std::clamp((int)(lq[di] - L'0'), 1, 4);
                        }
                    }
                    if (hasWord(lq, L"one")) return 1;
                    if (hasWord(lq, L"two")) return 2;
                    if (hasWord(lq, L"three")) return 3;
                    if (hasWord(lq, L"four")) return 4;
                    return 0;
                };
                int explicitN = detectExplicitCount();
                bool pluralVid = (hasWord(lq, L"videos") || hasWord(lq, L"clips") || hasWord(lq, L"some") ||
                                  hasWord(lq, L"few") || hasWord(lq, L"top") || hasWord(lq, L"best") || hasWord(lq, L"list"));
                bool singularVid = !pluralVid && (hasWord(lq, L"video") || hasWord(lq, L"clip") ||
                                                  hasWord(lq, L"trailer") || wantLatestVid || lq.rfind(L"play ", 0) == 0);
                bool pluralImg = (hasWord(lq, L"images") || hasWord(lq, L"photos") || hasWord(lq, L"pictures") ||
                                  hasWord(lq, L"pics") || hasWord(lq, L"wallpapers") || hasWord(lq, L"some") ||
                                  hasWord(lq, L"few") || hasWord(lq, L"gallery"));
                bool singularImg = !pluralImg && (hasWord(lq, L"image") || hasWord(lq, L"photo") ||
                                                  hasWord(lq, L"picture") || hasWord(lq, L"pic") || hasWord(lq, L"wallpaper"));
                size_t wantImgN = !wantImage ? 0
                                : (explicitN > 0) ? (size_t)explicitN
                                : (wantImage && wantVideo) ? 2
                                : (singularImg ? 1 : 4);
                size_t wantVidN = !wantVideo ? 0
                                : (explicitN > 0) ? (size_t)explicitN
                                : (wantImage && wantVideo) ? 2
                                : (singularVid ? 1 : 4);
                size_t gotImg = 0, gotVid = 0;

                if (wantImgN > 0) {
                    std::wstring cmUrl =
                        L"https://commons.wikimedia.org/w/api.php?action=query&generator=search&gsrnamespace=6"
                        L"&gsrsearch=" + UrlEncodePercentUtf8(mq + L" filetype:bitmap") +
                        L"&gsrlimit=12&prop=imageinfo&iiprop=url%7Cmime&iiurlwidth=480&format=json&formatversion=2";
                    std::string json = HttpGetFullUrl(cmUrl);
                    size_t pages = json.find("\"pages\"");
                    if (pages != std::string::npos) {
                        size_t cur = json.find('[', pages);
                        if (cur != std::string::npos) {
                            ++cur;
                            while (gotImg < wantImgN && !g_unloading) {
                                size_t o0 = json.find('{', cur);
                                if (o0 == std::string::npos) break;
                                int depth = 0; size_t o1 = o0; bool inStr = false, esc = false;
                                for (size_t k = o0; k < json.size(); ++k) {
                                    char c = json[k];
                                    if (inStr) { if (esc) esc = false; else if (c == '\\') esc = true; else if (c == '"') inStr = false; }
                                    else { if (c == '"') inStr = true; else if (c == '{') ++depth; else if (c == '}' && --depth == 0) { o1 = k + 1; break; } }
                                }
                                if (o1 <= o0) break;
                                std::wstring title, thumbUrl, imgUrl, descUrl, mime;
                                ExtractJsonStringScoped(json, "title", o0, o1, title);
                                ExtractJsonStringScoped(json, "thumburl", o0, o1, thumbUrl);
                                ExtractJsonStringScoped(json, "url", o0, o1, imgUrl);
                                ExtractJsonStringScoped(json, "descriptionurl", o0, o1, descUrl);
                                ExtractJsonStringScoped(json, "mime", o0, o1, mime);
                                bool goodMime = (mime == L"image/jpeg" || mime == L"image/png" || mime == L"image/webp");
                                if (goodMime && !thumbUrl.empty()) {
                                    if (title.rfind(L"File:", 0) == 0) title = title.substr(5);
                                    size_t dot = title.rfind(L'.');
                                    if (dot != std::wstring::npos && dot > 2) title.resize(dot);
                                    for (wchar_t& ch : title) if (ch == L'_') ch = L' ';
                                    WebResultCard card;
                                    card.kind = WebCardKind::Image;
                                    card.title = title.empty() ? mq : title;
                                    card.source = L"Photo";
                                    card.url = descUrl.empty() ? imgUrl : descUrl;
                                    card.thumbUrl = thumbUrl;
                                    card.fullImgUrl = imgUrl.empty() ? thumbUrl : imgUrl;
                                    memcpy(card.c1, kPals[out.cards.size() % 4][0], 3);
                                    memcpy(card.c2, kPals[out.cards.size() % 4][1], 3);
                                    out.cards.push_back(std::move(card));
                                    ++gotImg;
                                }
                                cur = o1;
                            }
                        }
                    }
                }

                if (wantVidN > 0) {
                    auto parseAgeMins = [](std::wstring const& pub) -> int64_t {
                        std::wstring lp = LowerCaseStr(pub);
                        int64_t num = 0;
                        bool gotNum = false;
                        for (size_t i = 0; i < lp.size(); ++i) {
                            if (lp[i] >= L'0' && lp[i] <= L'9') {
                                num = num * 10 + (lp[i] - L'0');
                                gotNum = true;
                            } else if (gotNum) break;
                        }
                        if (!gotNum || num <= 0) return 999999999LL;
                        if (lp.find(L"second") != std::wstring::npos) return 0;
                        if (lp.find(L"minute") != std::wstring::npos) return num;
                        if (lp.find(L"hour") != std::wstring::npos)   return num * 60LL;
                        if (lp.find(L"day") != std::wstring::npos)    return num * 1440LL;
                        if (lp.find(L"week") != std::wstring::npos)   return num * 10080LL;
                        if (lp.find(L"month") != std::wstring::npos)  return num * 43200LL;
                        if (lp.find(L"year") != std::wstring::npos)   return num * 525600LL;
                        return 999999999LL;
                    };
                    auto normCompact = [](std::wstring const& s) -> std::wstring {
                        std::wstring o;
                        for (wchar_t c : s) if (iswalnum(c)) o.push_back((wchar_t)towlower(c));
                        return o;
                    };
                    auto bigramSim = [](std::wstring const& a, std::wstring const& b) -> int {
                        if (a.size() < 2 || b.size() < 2) return 0;
                        if (a == b) return 100;
                        if (a.find(b) != std::wstring::npos || b.find(a) != std::wstring::npos) {
                            size_t mn = std::min(a.size(), b.size()), mx = std::max(a.size(), b.size());
                            return (int)(75 + (25 * mn) / std::max<size_t>(1, mx));
                        }
                        int hits = 0;
                        for (size_t i = 0; i + 1 < a.size(); ++i) {
                            if (b.find(a.substr(i, 2)) != std::wstring::npos) ++hits;
                        }
                        return (int)((200 * hits) / std::max<size_t>(1, (a.size() - 1) + (b.size() - 1)));
                    };
                    std::wstring mqNorm = normCompact(mq);

                    struct YtCand {
                        std::wstring vid, title, chan, len, pub;
                        int chanScore = 0;
                        int64_t ageMins = 999999999LL;
                        int order = 0;
                    };
                    std::vector<YtCand> cands;
                    std::unordered_set<std::string> seenIds;
                    auto scrapeYtUrl = [&](std::wstring const& url, int maxPull) {
                        std::string html = HttpGetFullUrl(url, true);
                        size_t pos = 0;
                        int pulled = 0;
                        while (pulled < maxPull && !g_unloading) {
                            size_t vr = html.find("\"videoRenderer\":{", pos);
                            if (vr == std::string::npos) break;
                            size_t o0 = html.find('{', vr + 16);
                            if (o0 == std::string::npos) break;
                            size_t o1 = std::min(html.size(), o0 + 4800);
                            std::wstring vid, vTitle, vChan, vLen, vPub;
                            ExtractJsonStringScoped(html, "videoId", o0, o1, vid);
                            size_t tPos = html.find("\"title\":{", o0);
                            if (tPos != std::string::npos && tPos < o1) {
                                if (!ExtractJsonStringScoped(html, "text", tPos, std::min(o1, tPos + 500), vTitle)) {
                                    ExtractJsonStringScoped(html, "simpleText", tPos, std::min(o1, tPos + 500), vTitle);
                                }
                            }
                            size_t oPos = html.find("\"ownerText\":{", o0);
                            if (oPos != std::string::npos && oPos < o1) {
                                ExtractJsonStringScoped(html, "text", oPos, std::min(o1, oPos + 400), vChan);
                            }
                            size_t pPos = html.find("\"publishedTimeText\":{", o0);
                            if (pPos != std::string::npos && pPos < o1) {
                                ExtractJsonStringScoped(html, "simpleText", pPos, std::min(o1, pPos + 300), vPub);
                            }
                            size_t lPos = html.find("\"lengthText\":{", o0);
                            if (lPos != std::string::npos && lPos < o1) {
                                ExtractJsonStringScoped(html, "simpleText", lPos, std::min(o1, lPos + 400), vLen);
                            }
                            std::string vidU8 = WideToUtf8(vid);
                            if (vidU8.size() == 11 && !vTitle.empty() && seenIds.insert(vidU8).second) {
                                YtCand c;
                                c.vid = std::move(vid);
                                c.title = std::move(vTitle);
                                c.chan = std::move(vChan);
                                c.len = std::move(vLen);
                                c.pub = std::move(vPub);
                                c.chanScore = bigramSim(mqNorm, normCompact(c.chan));
                                c.ageMins = parseAgeMins(c.pub);
                                c.order = (int)cands.size();
                                cands.push_back(std::move(c));
                                ++pulled;
                            }
                            pos = o0 + 20;
                        }
                    };

                    std::wstring baseYt = L"https://www.youtube.com/results?search_query=" + UrlEncodePercentUtf8(mq);
                    if (wantLatestVid) {
                        scrapeYtUrl(baseYt, 12);
                        scrapeYtUrl(baseYt + L"&sp=CAI%253D", 10);
                    } else {
                        scrapeYtUrl(baseYt, 12);
                    }

                    bool anyStrongChan = false;
                    for (auto const& c : cands) if (c.chanScore >= 62) { anyStrongChan = true; break; }
                    if (wantLatestVid || anyStrongChan) {
                        std::stable_sort(cands.begin(), cands.end(), [&](YtCand const& a, YtCand const& b) {
                            bool aMatch = (a.chanScore >= 62);
                            bool bMatch = (b.chanScore >= 62);
                            if (aMatch != bMatch) return aMatch > bMatch;
                            if (wantLatestVid) {
                                if (a.ageMins != b.ageMins) return a.ageMins < b.ageMins;
                            }
                            if (a.chanScore != b.chanScore && anyStrongChan) return a.chanScore > b.chanScore;
                            return a.order < b.order;
                        });
                    }

                    for (size_t ci = 0; ci < cands.size() && gotVid < wantVidN; ++ci) {
                        auto const& c = cands[ci];
                        WebResultCard card;
                        card.kind = WebCardKind::Video;
                        card.title = c.title;
                        std::wstring srcLbl = c.chan.empty() ? L"YouTube" : c.chan;
                        if (!c.pub.empty()) srcLbl += L" · " + c.pub;
                        card.source = std::move(srcLbl);
                        card.badge = c.len;
                        card.url = L"https://www.youtube.com/watch?v=" + c.vid;
                        card.thumbUrl = L"https://i.ytimg.com/vi/" + c.vid + L"/hqdefault.jpg";
                        memcpy(card.c1, kPals[out.cards.size() % 4][0], 3);
                        memcpy(card.c2, kPals[out.cards.size() % 4][1], 3);
                        out.cards.push_back(std::move(card));
                        ++gotVid;
                    }
                }

                if (gotImg > 0 && gotVid > 0) {
                    out.summary = L"Here are photos and videos for \"" + mq + L"\".";
                } else if (gotVid == 1) {
                    out.summary = L"Here is the video for \"" + mq + L"\". Click the card to play.";
                } else if (gotVid > 1) {
                    out.summary = L"Found " + std::to_wstring(gotVid) + L" videos for \"" + mq + L"\". Click any card to play.";
                } else if (gotImg == 1) {
                    out.summary = L"Here is a photo for \"" + mq + L"\". Click it to view larger.";
                } else if (gotImg > 1) {
                    out.summary = L"Here are " + std::to_wstring(gotImg) + L" photos for \"" + mq + L"\". Click any photo to view larger.";
                }
            } else if (!isCasualChat && !isMetaFollowUp && q.size() >= 2 &&
                       (allowAutoWiki || hasWord(lq, L"wiki") || hasWord(lq, L"wikipedia") || hasWord(lq, L"sources"))) {
                for (PCWSTR pfx : {L"what is ", L"what's ", L"who is ", L"tell me about ", L"search for ", L"search ", L"show me "}) {
                    size_t len = wcslen(pfx);
                    if (lq.rfind(pfx, 0) == 0 && q.size() > len + 1) {
                        q = q.substr(len);
                        break;
                    }
                }
                std::wstring wikiUrl =
                    L"https://en.wikipedia.org/w/api.php?action=query&generator=search&gsrsearch=" +
                    UrlEncodePercentUtf8(q) +
                    L"&gsrlimit=6&prop=pageimages%7Cextracts%7Cinfo&inprop=url&exintro=1&explaintext=1"
                    L"&exsentences=2&piprop=thumbnail&pithumbsize=320&format=json&formatversion=2";
                std::string json = HttpGetFullUrl(wikiUrl);
                size_t pages = json.find("\"pages\"");
                if (pages != std::string::npos) {
                    size_t cur = json.find('[', pages);
                    if (cur != std::string::npos) {
                        ++cur;
                        std::vector<WebResultCard> withThumb, noThumb;
                        while (withThumb.size() + noThumb.size() < 6 && !g_unloading) {
                            size_t o0 = json.find('{', cur);
                            if (o0 == std::string::npos) break;
                            int depth = 0; size_t o1 = o0; bool inStr = false, esc = false;
                            for (size_t k = o0; k < json.size(); ++k) {
                                char c = json[k];
                                if (inStr) { if (esc) esc = false; else if (c == '\\') esc = true; else if (c == '"') inStr = false; }
                                else { if (c == '"') inStr = true; else if (c == '{') ++depth; else if (c == '}' && --depth == 0) { o1 = k + 1; break; } }
                            }
                            if (o1 <= o0) break;
                            std::wstring title, extract, fullUrl, thumbUrl;
                            ExtractJsonStringScoped(json, "title", o0, o1, title);
                            ExtractJsonStringScoped(json, "extract", o0, o1, extract);
                            ExtractJsonStringScoped(json, "fullurl", o0, o1, fullUrl);
                            ExtractJsonStringScoped(json, "source", o0, o1, thumbUrl);
                            if (!title.empty()) {
                                if (out.summary.empty() && !extract.empty()) {
                                    out.summary = extract.size() > 240 ? extract.substr(0, 237) + L"\u2026" : extract;
                                }
                                WebResultCard card;
                                card.kind = WebCardKind::Article;
                                card.title = title;
                                card.source = L"Wikipedia";
                                card.url = fullUrl.empty() ? (L"https://en.wikipedia.org/wiki/" + UrlEncodePercentUtf8(title)) : fullUrl;
                                card.thumbUrl = thumbUrl;
                                if (!thumbUrl.empty()) withThumb.push_back(std::move(card));
                                else noThumb.push_back(std::move(card));
                            }
                            cur = o1;
                        }
                        for (auto& c : withThumb) {
                            if (out.cards.size() >= 3) break;
                            memcpy(c.c1, kPals[out.cards.size() % 4][0], 3);
                            memcpy(c.c2, kPals[out.cards.size() % 4][1], 3);
                            out.cards.push_back(std::move(c));
                        }
                        for (auto& c : noThumb) {
                            if (out.cards.size() >= 3) break;
                            memcpy(c.c1, kPals[out.cards.size() % 4][0], 3);
                            memcpy(c.c2, kPals[out.cards.size() % 4][1], 3);
                            out.cards.push_back(std::move(c));
                        }
                    }
                }
            }
        }
    } catch (...) {
    }
    if (SUCCEEDED(hrCo)) CoUninitialize();
    return out;
}

struct ChatTurn {
    bool isUser = false;
    std::wstring text;
    std::wstring meta;
    uint64_t webSeq = 0;
    std::wstring imgPath;       // saved path for generated image or local uploaded photo
    std::vector<BYTE> imgPx;    // cached premultiplied BGRA display bitmap
    int imgW = 0, imgH = 0;
    bool isGeneratedImg = false;
};

struct ChatResult {
    bool ok = false;
    std::wstring reply;
    std::wstring meta;
    std::wstring imgPath;
    std::vector<BYTE> imgPx;
    int imgW = 0, imgH = 0;
    bool isGeneratedImg = false;
};

struct EncodedAttachImg {
    bool ok = false;
    std::string b64;
    std::string mime = "image/jpeg";
    std::wstring label;
    std::wstring srcPath;
    int origW = 0, origH = 0;
    std::vector<BYTE> thumbPx;
    int thumbW = 0, thumbH = 0;
    std::vector<BYTE> fullPx;
    int fullW = 0, fullH = 0;
};

void ParseHostPort(std::wstring const& url, std::wstring& host, WORD& port, bool& https, std::wstring* outPath = nullptr) {
    https = true;
    port = 443;
    std::wstring u = url;
    while (!u.empty() && iswspace(u.front())) u.erase(u.begin());
    while (!u.empty() && iswspace(u.back())) u.pop_back();
    if (u.rfind(L"https://", 0) == 0) { u = u.substr(8); https = true; port = 443; }
    else if (u.rfind(L"http://", 0) == 0) { u = u.substr(7); https = false; port = 80; }
    size_t sl = u.find(L'/');
    if (sl != std::wstring::npos) {
        if (outPath) *outPath = u.substr(sl);
        u.resize(sl);
    }
    size_t col = u.rfind(L':');
    if (col != std::wstring::npos) {
        int p = _wtoi(u.substr(col + 1).c_str());
        if (p > 0 && p <= 65535) port = (WORD)p;
        u.resize(col);
    }
    host = u.empty() ? L"127.0.0.1" : u;
}

std::string Base64EncodeBytes(BYTE const* data, size_t len) {
    static constexpr char kTab[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((len + 2) / 3) * 4);
    for (size_t i = 0; i < len; i += 3) {
        uint32_t v = ((uint32_t)data[i]) << 16;
        if (i + 1 < len) v |= ((uint32_t)data[i + 1]) << 8;
        if (i + 2 < len) v |= (uint32_t)data[i + 2];
        out.push_back(kTab[(v >> 18) & 63]);
        out.push_back(kTab[(v >> 12) & 63]);
        out.push_back(i + 1 < len ? kTab[(v >> 6) & 63] : '=');
        out.push_back(i + 2 < len ? kTab[v & 63] : '=');
    }
    return out;
}

bool Base64DecodeBytes(std::string const& b64, std::vector<BYTE>& out) {
    out.clear();
    if (b64.empty()) return false;
    static const auto kDec = [] {
        std::array<int8_t, 256> t;
        t.fill(-1);
        for (int i = 'A'; i <= 'Z'; ++i) t[i] = (int8_t)(i - 'A');
        for (int i = 'a'; i <= 'z'; ++i) t[i] = (int8_t)(i - 'a' + 26);
        for (int i = '0'; i <= '9'; ++i) t[i] = (int8_t)(i - '0' + 52);
        t[(unsigned char)'+'] = 62;
        t[(unsigned char)'/'] = 63;
        t[(unsigned char)'-'] = 62;
        t[(unsigned char)'_'] = 63;
        return t;
    }();
    out.reserve((b64.size() * 3) / 4);
    uint32_t val = 0;
    int bits = -8;
    for (unsigned char c : b64) {
        if (c == '=') break;
        int8_t d = kDec[c];
        if (d < 0) continue;
        val = (val << 6) | (uint32_t)d;
        bits += 6;
        if (bits >= 0) {
            out.push_back((BYTE)((val >> bits) & 0xFF));
            bits -= 8;
        }
    }
    return !out.empty();
}

bool CopyPbgraToClipboard(HWND owner, BYTE const* pbgra, int w, int h) {
    if (!pbgra || w <= 0 || h <= 0) return false;
    size_t rowBytes = (size_t)w * 4;
    size_t imgBytes = rowBytes * (size_t)h;
    HGLOBAL hg = GlobalAlloc(GMEM_MOVEABLE, sizeof(BITMAPINFOHEADER) + imgBytes);
    if (!hg) return false;
    BYTE* dst = (BYTE*)GlobalLock(hg);
    if (!dst) { GlobalFree(hg); return false; }
    BITMAPINFOHEADER bih{};
    bih.biSize = sizeof(bih);
    bih.biWidth = w;
    bih.biHeight = h; // bottom-up DIB for maximum compatibility across Chrome/Edge/apps
    bih.biPlanes = 1;
    bih.biBitCount = 32;
    bih.biCompression = BI_RGB;
    bih.biSizeImage = (DWORD)imgBytes;
    memcpy(dst, &bih, sizeof(bih));
    BYTE* pixDst = dst + sizeof(bih);
    for (int y = 0; y < h; ++y) {
        BYTE const* srcRow = pbgra + (size_t)(h - 1 - y) * rowBytes;
        BYTE* dstRow = pixDst + (size_t)y * rowBytes;
        for (int x = 0; x < w; ++x) {
            BYTE a = srcRow[x * 4 + 3];
            if (a == 255 || a == 0) {
                dstRow[x * 4 + 0] = srcRow[x * 4 + 0];
                dstRow[x * 4 + 1] = srcRow[x * 4 + 1];
                dstRow[x * 4 + 2] = srcRow[x * 4 + 2];
                dstRow[x * 4 + 3] = 255;
            } else {
                dstRow[x * 4 + 0] = (BYTE)std::min(255, (int)srcRow[x * 4 + 0] * 255 / a);
                dstRow[x * 4 + 1] = (BYTE)std::min(255, (int)srcRow[x * 4 + 1] * 255 / a);
                dstRow[x * 4 + 2] = (BYTE)std::min(255, (int)srcRow[x * 4 + 2] * 255 / a);
                dstRow[x * 4 + 3] = 255;
            }
        }
    }
    GlobalUnlock(hg);
    if (!OpenClipboard(owner)) { GlobalFree(hg); return false; }
    EmptyClipboard();
    if (!SetClipboardData(CF_DIB, hg)) GlobalFree(hg);
    CloseClipboard();
    return true;
}

bool SavePbgraToPngFile(BYTE const* pbgra, int w, int h, std::wstring const& outPath) {
    if (!pbgra || w <= 0 || h <= 0 || outPath.empty()) return false;
    static constexpr GUID kGuidContainerPng = {0x1b7cfaf4, 0x713f, 0x473c, {0xbb, 0xcd, 0x61, 0x37, 0x42, 0x5f, 0xae, 0xaf}};
    static constexpr GUID kGuidWicBgra      = {0x6fddc324, 0x4e03, 0x4bfe, {0xb1, 0x85, 0x3d, 0x77, 0x76, 0x8d, 0xc9, 0x10}};
    HRESULT hrCo = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    bool ok = false;
    {
        winrt::com_ptr<IWICImagingFactory> wic;
        winrt::com_ptr<IWICStream> strm;
        winrt::com_ptr<IWICBitmapEncoder> enc;
        winrt::com_ptr<IWICBitmapFrameEncode> frame;
        if (SUCCEEDED(CoCreateInstance(kWICImagingFactoryId, nullptr, CLSCTX_INPROC_SERVER,
                                       kIWICImagingFactoryId, wic.put_void())) &&
            SUCCEEDED(wic->CreateStream(strm.put())) &&
            SUCCEEDED(strm->InitializeFromFilename(outPath.c_str(), GENERIC_WRITE)) &&
            SUCCEEDED(wic->CreateEncoder(kGuidContainerPng, nullptr, enc.put())) &&
            SUCCEEDED(enc->Initialize(strm.get(), WICBitmapEncoderNoCache)) &&
            SUCCEEDED(enc->CreateNewFrame(frame.put(), nullptr)) &&
            SUCCEEDED(frame->Initialize(nullptr)) &&
            SUCCEEDED(frame->SetSize((UINT)w, (UINT)h))) {
            WICPixelFormatGUID pf = kGuidWicBgra;
            if (SUCCEEDED(frame->SetPixelFormat(&pf)) &&
                SUCCEEDED(frame->WritePixels((UINT)h, (UINT)(w * 4), (UINT)((size_t)w * h * 4), const_cast<BYTE*>(pbgra))) &&
                SUCCEEDED(frame->Commit()) &&
                SUCCEEDED(enc->Commit())) {
                ok = true;
            }
        }
    }
    if (SUCCEEDED(hrCo)) CoUninitialize();
    return ok;
}

std::wstring QuickSaveSnipPng(BYTE const* pbgra, int w, int h, std::wstring* outFolderLabel = nullptr) {
    if (!pbgra || w <= 0 || h <= 0) return {};
    WCHAR picBuf[MAX_PATH * 2]{};
    DWORD n = ExpandEnvironmentStringsW(L"%USERPROFILE%\\Pictures\\Screenshots", picBuf, ARRAYSIZE(picBuf));
    std::wstring dir;
    if (n > 1 && n < ARRAYSIZE(picBuf)) {
        dir.assign(picBuf, n - 1);
        CreateDirectoryW(dir.c_str(), nullptr);
        DWORD attr = GetFileAttributesW(dir.c_str());
        if (attr == INVALID_FILE_ATTRIBUTES || !(attr & FILE_ATTRIBUTE_DIRECTORY)) dir.clear();
        else if (outFolderLabel) *outFolderLabel = L"Screenshots";
    }
    if (dir.empty()) {
        dir = ConfigDirPath() + L"\\snips";
        CreateDirectoryW(ConfigDirPath().c_str(), nullptr);
        CreateDirectoryW(dir.c_str(), nullptr);
        if (outFolderLabel) *outFolderLabel = L"Snips folder";
    }
    SYSTEMTIME st{};
    GetLocalTime(&st);
    WCHAR fn[96]{};
    swprintf_s(fn, L"\\Snip_%04u%02u%02u_%02u%02u%02u.png",
               st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    std::wstring full = dir + fn;
    return SavePbgraToPngFile(pbgra, w, h, full) ? full : std::wstring();
}

// Offline built-in Windows 11 WinRT OCR (must be called on an MTA background worker thread!)
std::wstring RecognizeTextFromPbgra(std::vector<BYTE> const& px, int w, int h) {
    if (px.empty() || w <= 2 || h <= 2) return {};
    std::wstring out;
    HRESULT hrCo = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    try {
        namespace wmo = winrt::Windows::Media::Ocr;
        namespace wgi = winrt::Windows::Graphics::Imaging;

        wmo::OcrEngine engine = wmo::OcrEngine::TryCreateFromUserProfileLanguages();
        if (!engine) {
            auto langs = wmo::OcrEngine::AvailableRecognizerLanguages();
            if (langs && langs.Size() > 0) {
                engine = wmo::OcrEngine::TryCreateFromLanguage(langs.GetAt(0));
            }
        }
        if (engine) {
            int maxDim = (int)std::max<uint32_t>(512u, wmo::OcrEngine::MaxImageDimension());
            int tw = w, th = h;
            // Upscale small crops 2x for dramatically sharper OCR on small UI/code fonts; clamp if > maxDim
            if (std::min(w, h) < 160 && std::max(w, h) * 2 <= maxDim) {
                tw = w * 2;
                th = h * 2;
            } else if (std::max(w, h) > maxDim) {
                double sc = (double)maxDim / (double)std::max(w, h);
                tw = std::max(4, (int)std::lround(w * sc));
                th = std::max(4, (int)std::lround(h * sc));
            }
            std::vector<BYTE> scaled;
            std::vector<BYTE> const* usePx = &px;
            if ((tw != w || th != h) && ScalePixelsWIC(px, w, h, tw, th, scaled) &&
                scaled.size() == (size_t)tw * th * 4) {
                usePx = &scaled;
            } else {
                tw = w; th = h;
            }

            uint32_t byteLen = (uint32_t)usePx->size();
            wss::Buffer buf(byteLen);
            buf.Length(byteLen);
            BYTE* dst = nullptr;
            winrt::check_hresult(buf.as<IDockBufferByteAccess>()->Buffer(&dst));
            memcpy(dst, usePx->data(), byteLen);

            auto softBmp = wgi::SoftwareBitmap::CreateCopyFromBuffer(
                buf, wgi::BitmapPixelFormat::Bgra8, tw, th, wgi::BitmapAlphaMode::Premultiplied);
            auto res = engine.RecognizeAsync(softBmp).get();
            if (res) {
                auto lines = res.Lines();
                if (lines && lines.Size() > 0) {
                    for (uint32_t i = 0; i < lines.Size(); ++i) {
                        std::wstring lt(lines.GetAt(i).Text());
                        if (lt.empty()) continue;
                        if (!out.empty()) out += L"\r\n";
                        out += lt;
                    }
                } else {
                    out.assign(res.Text());
                }
            }
        }
    } catch (...) {
        out.clear();
    }
    if (SUCCEEDED(hrCo)) CoUninitialize();
    return out;
}

bool EncodePbgraToJpegB64(BYTE const* pbgra, int w, int h, int maxSide, std::string& outB64) {
    outB64.clear();
    if (!pbgra || w <= 0 || h <= 0) return false;
    int tw = w, th = h;
    if (std::max(w, h) > maxSide && maxSide > 16) {
        double sc = (double)maxSide / (double)std::max(w, h);
        tw = std::max(1, (int)std::lround(w * sc));
        th = std::max(1, (int)std::lround(h * sc));
    }
    std::vector<BYTE> scaled;
    BYTE const* usePtr = pbgra;
    if (tw != w || th != h) {
        std::vector<BYTE> tmpSrc(pbgra, pbgra + (size_t)w * h * 4);
        if (!ScalePixelsWIC(tmpSrc, w, h, tw, th, scaled)) return false;
        usePtr = scaled.data();
    }
    // Convert to opaque 24-bit BGR for compact high-quality JPEG (~150-300 KB)
    int stride24 = ((tw * 3 + 3) & ~3);
    std::vector<BYTE> bgr24((size_t)stride24 * th, 0);
    for (int y = 0; y < th; ++y) {
        BYTE const* sr = usePtr + (size_t)y * tw * 4;
        BYTE* dr = bgr24.data() + (size_t)y * stride24;
        for (int x = 0; x < tw; ++x) {
            BYTE a = sr[x * 4 + 3];
            if (a == 255) {
                dr[x * 3 + 0] = sr[x * 4 + 0];
                dr[x * 3 + 1] = sr[x * 4 + 1];
                dr[x * 3 + 2] = sr[x * 4 + 2];
            } else {
                int inv = 255 - a;
                dr[x * 3 + 0] = (BYTE)std::min(255, (int)sr[x * 4 + 0] + inv);
                dr[x * 3 + 1] = (BYTE)std::min(255, (int)sr[x * 4 + 1] + inv);
                dr[x * 3 + 2] = (BYTE)std::min(255, (int)sr[x * 4 + 2] + inv);
            }
        }
    }
    static constexpr GUID kGuidContainerJpeg = {0x19e4a5aa, 0x5662, 0x4fc5, {0xa0, 0xc0, 0x17, 0x58, 0x02, 0x8e, 0x10, 0x57}};
    static constexpr GUID kGuidWicBgr24      = {0x6fddc324, 0x4e03, 0x4bfe, {0xb1, 0x85, 0x3d, 0x77, 0x76, 0x8d, 0xc9, 0x0c}};
    HRESULT hrCo = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    winrt::com_ptr<IWICImagingFactory> wic;
    winrt::com_ptr<IStream> memStrm;
    winrt::com_ptr<IWICBitmapEncoder> enc;
    winrt::com_ptr<IWICBitmapFrameEncode> frame;
    if (SUCCEEDED(CoCreateInstance(kWICImagingFactoryId, nullptr, CLSCTX_INPROC_SERVER,
                                   kIWICImagingFactoryId, wic.put_void())) &&
        SUCCEEDED(CreateStreamOnHGlobal(nullptr, TRUE, memStrm.put())) &&
        SUCCEEDED(wic->CreateEncoder(kGuidContainerJpeg, nullptr, enc.put())) &&
        SUCCEEDED(enc->Initialize(memStrm.get(), WICBitmapEncoderNoCache)) &&
        SUCCEEDED(enc->CreateNewFrame(frame.put(), nullptr)) &&
        SUCCEEDED(frame->Initialize(nullptr)) &&
        SUCCEEDED(frame->SetSize((UINT)tw, (UINT)th))) {
        WICPixelFormatGUID pf = kGuidWicBgr24;
        if (SUCCEEDED(frame->SetPixelFormat(&pf)) &&
            SUCCEEDED(frame->WritePixels((UINT)th, (UINT)stride24, (UINT)bgr24.size(), bgr24.data())) &&
            SUCCEEDED(frame->Commit()) &&
            SUCCEEDED(enc->Commit())) {
            HGLOBAL hg = nullptr;
            if (SUCCEEDED(GetHGlobalFromStream(memStrm.get(), &hg)) && hg) {
                SIZE_T sz = GlobalSize(hg);
                if (BYTE const* p = (BYTE const*)GlobalLock(hg)) {
                    if (sz > 0 && sz < (6u << 20)) outB64 = Base64EncodeBytes(p, (size_t)sz);
                    GlobalUnlock(hg);
                }
            }
        }
    }
    if (SUCCEEDED(hrCo)) CoUninitialize();
    return !outB64.empty();
}

EncodedAttachImg BuildAttachFromPbgra(std::vector<BYTE> const& px, int w, int h,
                                      std::wstring const& label, std::wstring const& srcPath = {}) {
    EncodedAttachImg out;
    if (px.empty() || w <= 0 || h <= 0) return out;
    out.origW = w;
    out.origH = h;
    out.label = label;
    out.srcPath = srcPath;
    if (!EncodePbgraToJpegB64(px.data(), w, h, 1440, out.b64)) return out;
    out.mime = "image/jpeg";
    auto makeScaled = [&](int maxW, int maxH, std::vector<BYTE>& dst, int& dw, int& dh) {
        double sc = std::min({1.0, (double)maxW / w, (double)maxH / h});
        dw = std::max(1, (int)std::lround(w * sc));
        dh = std::max(1, (int)std::lround(h * sc));
        if (dw == w && dh == h) {
            dst = px;
        } else if (!ScalePixelsWIC(px, w, h, dw, dh, dst)) {
            dw = w; dh = h; dst = px;
        }
    };
    makeScaled(340, 240, out.thumbPx, out.thumbW, out.thumbH);
    makeScaled(720, 520, out.fullPx, out.fullW, out.fullH);
    out.ok = !out.b64.empty() && !out.thumbPx.empty();
    return out;
}

bool IsSupportedPhotoExt(std::wstring const& path) {
    size_t dot = path.rfind(L'.');
    if (dot == std::wstring::npos) return false;
    std::wstring ext = LowerCaseStr(path.substr(dot));
    return ext == L".png" || ext == L".jpg" || ext == L".jpeg" || ext == L".webp" ||
           ext == L".bmp" || ext == L".gif" || ext == L".tif" || ext == L".tiff";
}

EncodedAttachImg BuildAttachFromFile(std::wstring const& path) {
    EncodedAttachImg out;
    if (path.empty()) return out;
    int w = 0, h = 0;
    std::vector<BYTE> px;
    if (!LoadImagePixels(path, 1440, w, h, px) || px.empty()) return out;
    size_t sl = path.find_last_of(L"\\/");
    std::wstring leaf = (sl != std::wstring::npos && sl + 1 < path.size()) ? path.substr(sl + 1) : path;
    return BuildAttachFromPbgra(px, w, h, leaf, path);
}

bool DecodeDibBytesToPbgra(BYTE const* dib, size_t dibLen, std::vector<BYTE>& outPx, int& outW, int& outH) {
    outPx.clear();
    outW = outH = 0;
    if (!dib || dibLen < sizeof(BITMAPINFOHEADER)) return false;
    auto const* bi = (BITMAPINFOHEADER const*)dib;
    int w = bi->biWidth;
    int h = std::abs(bi->biHeight);
    if (w <= 0 || h <= 0 || w > 8192 || h > 8192) return false;
    HDC scr = GetDC(nullptr);
    if (!scr) return false;
    HDC mem = CreateCompatibleDC(scr);
    BITMAPINFO dstBi{};
    dstBi.bmiHeader = {sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB};
    void* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(mem, &dstBi, DIB_RGB_COLORS, &bits, nullptr, 0);
    bool ok = false;
    if (bmp && bits) {
        HGDIOBJ old = SelectObject(mem, bmp);
        DWORD clrUsed = bi->biClrUsed;
        if (clrUsed == 0 && bi->biBitCount <= 8) clrUsed = 1u << bi->biBitCount;
        DWORD maskBytes = (bi->biCompression == BI_BITFIELDS && bi->biSize == sizeof(BITMAPINFOHEADER)) ? 12u : 0u;
        size_t off = (size_t)bi->biSize + (size_t)clrUsed * 4 + maskBytes;
        if (off < dibLen) {
            SetStretchBltMode(mem, HALFTONE);
            StretchDIBits(mem, 0, 0, w, h, 0, 0, w, h, dib + off, (BITMAPINFO const*)bi, DIB_RGB_COLORS, SRCCOPY);
            outPx.resize((size_t)w * h * 4);
            memcpy(outPx.data(), bits, outPx.size());
            for (size_t i = 3; i < outPx.size(); i += 4) outPx[i] = 255;
            outW = w;
            outH = h;
            ok = true;
        }
        SelectObject(mem, old);
        DeleteObject(bmp);
    }
    DeleteDC(mem);
    ReleaseDC(nullptr, scr);
    return ok;
}

std::wstring SaveAiGeneratedImageFile(std::vector<BYTE> const& bytes, PCWSTR ext) {
    if (bytes.empty()) return {};
    std::wstring dir = ConfigDirPath() + L"\\ai_images";
    CreateDirectoryW(ConfigDirPath().c_str(), nullptr);
    CreateDirectoryW(dir.c_str(), nullptr);
    SYSTEMTIME st{};
    GetLocalTime(&st);
    WCHAR fn[96]{};
    swprintf_s(fn, L"\\ai_%04u%02u%02u_%02u%02u%02u_%03u.%ls",
               st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, ext);
    std::wstring full = dir + fn;
    HANDLE h = CreateFileW(full.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return {};
    DWORD wr = 0;
    bool ok = WriteFile(h, bytes.data(), (DWORD)bytes.size(), &wr, nullptr) && wr == bytes.size();
    CloseHandle(h);
    return ok ? full : std::wstring();
}

bool ProviderSupportsImageGen(SiriProvider prov) {
    return prov == SiriProvider::Gemini || prov == SiriProvider::OpenAI;
}

bool ProviderSupportsVision(SiriProvider prov) {
    return prov != SiriProvider::DeepSeek;
}

ChatResult ExecuteImageGenRequest(SiriProvider prov, std::wstring const& customModel,
                                  std::wstring const& apiKey, std::wstring const& prompt) {
    ULONGLONG t0 = GetTickCount64();
    auto const& pm = GetMeta(prov);
    if (!ProviderSupportsImageGen(prov)) {
        return {false, L"Inline image generation is available on Gemini and ChatGPT (OpenAI). Switch provider from the + menu.", pm.shortName};
    }
    if (apiKey.empty()) {
        return {false, L"Save an API key for " + std::wstring(pm.displayName) + L" in AI & Spotlight Settings to generate images.", pm.shortName};
    }

    std::string promptU8 = JsonEscapeUtf8(WideToUtf8(prompt));
    std::string imgB64;
    std::string captionU8;
    std::wstring usedModel;
    DWORD lastStatus = 0;
    DWORD lastWinErr = 0;
    std::string lastResp;

    if (prov == SiriProvider::Gemini) {
        std::vector<std::wstring> models;
        if (!customModel.empty() && LowerCaseStr(customModel).find(L"image") != std::wstring::npos) {
            models.push_back(customModel);
        }
        models.push_back(L"gemini-3.1-flash-image-preview");
        models.push_back(L"gemini-2.5-flash-image");
        models.push_back(L"gemini-3-pro-image-preview");

        std::wstring headers = L"Content-Type: application/json\r\n" + std::wstring(L"x-goog-api-key: ") + apiKey + L"\r\n";
        std::string body = "{\"contents\":[{\"role\":\"user\",\"parts\":[{\"text\":\"" + promptU8 +
                           "\"}]}],\"generationConfig\":{\"responseModalities\":[\"TEXT\",\"IMAGE\"]}}";

        for (auto const& mdl : models) {
            std::wstring path = L"/v1beta/models/" + mdl + L":generateContent";
            DWORD st = 0, we = 0;
            std::string resp;
            if (HttpPostBytes(L"generativelanguage.googleapis.com", 443, true, path, headers,
                              body.data(), (DWORD)body.size(), st, resp, &we)) {
                lastStatus = st; lastResp = resp;
                if (st >= 200 && st < 300) {
                    size_t cand = resp.find("\"candidates\"");
                    size_t base = (cand == std::string::npos) ? 0 : cand;
                    size_t idPos = resp.find("\"inlineData\"", base);
                    if (idPos == std::string::npos) idPos = resp.find("\"inline_data\"", base);
                    if (idPos != std::string::npos && ExtractJsonStringField(resp, "data", idPos, imgB64) && !imgB64.empty()) {
                        ExtractJsonStringField(resp, "text", base, captionU8);
                        usedModel = mdl;
                        break;
                    }
                }
                if (st != 404 && st != 400 && st != 429 && st != 503) break;
            } else {
                lastWinErr = we;
                break;
            }
        }
    } else if (prov == SiriProvider::OpenAI) {
        std::vector<std::wstring> models = {L"gpt-image-2.5-sunburst", L"gpt-image-2", L"gpt-image-1.5"};
        std::wstring headers = L"Content-Type: application/json\r\nAuthorization: Bearer " + apiKey + L"\r\n";
        for (auto const& mdl : models) {
            std::string body = "{\"model\":\"" + JsonEscapeUtf8(WideToUtf8(mdl)) +
                               "\",\"prompt\":\"" + promptU8 + "\",\"size\":\"1024x1024\"}";
            DWORD st = 0, we = 0;
            std::string resp;
            if (HttpPostBytes(L"api.openai.com", 443, true, L"/v1/images/generations", headers,
                              body.data(), (DWORD)body.size(), st, resp, &we)) {
                lastStatus = st; lastResp = resp;
                if (st >= 200 && st < 300 && ExtractJsonStringField(resp, "b64_json", 0, imgB64) && !imgB64.empty()) {
                    usedModel = mdl;
                    break;
                }
                if (st != 404 && st != 400 && st != 429 && st != 503) break;
            } else {
                lastWinErr = we;
                break;
            }
        }
    }

    ULONGLONG ms = GetTickCount64() - t0;
    WCHAR latBuf[32]{};
    swprintf_s(latBuf, L"%.1fs", ms / 1000.0);
    std::wstring meta = std::wstring(pm.shortName) + L" \u00B7 " + (usedModel.empty() ? L"Image" : usedModel) + L" \u00B7 " + latBuf;

    if (imgB64.empty()) {
        if (lastStatus == 0) {
            return {false, L"Could not reach " + std::wstring(pm.displayName) +
                               (lastWinErr ? (L" (WinHTTP " + std::to_wstring(lastWinErr) + L")") : L"") +
                               L". Check connection or retry.", meta};
        }
        if (lastStatus == 401 || lastStatus == 403) {
            return {false, L"Invalid or unauthorized API key for " + std::wstring(pm.shortName) + L".", meta};
        }
        if (lastStatus == 429) {
            return {false, L"Rate limit or billing quota reached for image generation on " + std::wstring(pm.shortName) + L".", meta};
        }
        std::string errMsg;
        ExtractJsonStringField(lastResp, "message", 0, errMsg);
        if (errMsg.size() > 160) errMsg.resize(157), errMsg += "...";
        std::wstring msg = errMsg.empty() ? (L"Image generation returned HTTP " + std::to_wstring(lastStatus) + L" without image data.")
                                          : (L"HTTP " + std::to_wstring(lastStatus) + L": " + Utf8ToWide(errMsg));
        return {false, msg, meta};
    }

    std::vector<BYTE> rawImg;
    if (!Base64DecodeBytes(imgB64, rawImg)) {
        return {false, L"Failed to decode generated image data.", meta};
    }
    bool isJpg = (rawImg.size() >= 2 && rawImg[0] == 0xFF && rawImg[1] == 0xD8);
    std::wstring saved = SaveAiGeneratedImageFile(rawImg, isJpg ? L"jpg" : L"png");

    HRESULT hrCo = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    std::string rawStr((char const*)rawImg.data(), rawImg.size());
    std::vector<BYTE> dispPx;
    int dispW = 0, dispH = 0;
    DecodeWebImageWic(rawStr, 540, 400, dispPx, dispW, dispH);
    if (SUCCEEDED(hrCo)) CoUninitialize();

    std::wstring cap = captionU8.empty() ? L"Generated image" : Utf8ToWide(captionU8);
    if (cap.size() > 260) { cap.resize(257); cap += L"..."; }
    return {true, std::move(cap), std::move(meta), std::move(saved), std::move(dispPx), dispW, dispH, true};
}

// Captures a scaled JPEG/PNG snapshot of the primary/active screen for "Ask Siri About Screen" (Visual Intelligence)
std::string CaptureScreenBase64Png(RECT const& monRect) {
    int sw = std::max(16, (int)(monRect.right - monRect.left));
    int sh = std::max(16, (int)(monRect.bottom - monRect.top));
    int tw = std::min(1024, sw);
    int th = std::max(16, (int)std::lround((double)sh * tw / sw));
    HDC scr = GetDC(nullptr);
    if (!scr) return {};
    HDC mem = CreateCompatibleDC(scr);
    BITMAPINFO bi{};
    bi.bmiHeader = {sizeof(BITMAPINFOHEADER), tw, -th, 1, 32, BI_RGB};
    void* bits = nullptr;
    HBITMAP dib = CreateDIBSection(mem, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    std::string b64;
    if (dib && bits) {
        HGDIOBJ old = SelectObject(mem, dib);
        SetStretchBltMode(mem, HALFTONE);
        StretchBlt(mem, 0, 0, tw, th, scr, monRect.left, monRect.top, sw, sh, SRCCOPY);
        SelectObject(mem, old);
        for (size_t i = 3; i < (size_t)tw * th * 4; i += 4) ((BYTE*)bits)[i] = 255;

        static constexpr GUID kGuidContainerPng = {0x1b7cfaf4, 0x713f, 0x473c, {0xbb, 0xcd, 0x61, 0x37, 0x42, 0x5f, 0xae, 0xaf}};
        static constexpr GUID kGuidWicBgra = {0x6fddc324, 0x4e03, 0x4bfe, {0xb1, 0x85, 0x3d, 0x77, 0x76, 0x8d, 0xc9, 0x10}};
        HRESULT hrCo = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        winrt::com_ptr<IWICImagingFactory> wic;
        winrt::com_ptr<IStream> memStrm;
        winrt::com_ptr<IWICBitmapEncoder> enc;
        winrt::com_ptr<IWICBitmapFrameEncode> frame;
        if (SUCCEEDED(CoCreateInstance(kWICImagingFactoryId, nullptr, CLSCTX_INPROC_SERVER,
                                       kIWICImagingFactoryId, wic.put_void())) &&
            SUCCEEDED(CreateStreamOnHGlobal(nullptr, TRUE, memStrm.put())) &&
            SUCCEEDED(wic->CreateEncoder(kGuidContainerPng, nullptr, enc.put())) &&
            SUCCEEDED(enc->Initialize(memStrm.get(), WICBitmapEncoderNoCache)) &&
            SUCCEEDED(enc->CreateNewFrame(frame.put(), nullptr)) &&
            SUCCEEDED(frame->Initialize(nullptr)) &&
            SUCCEEDED(frame->SetSize((UINT)tw, (UINT)th))) {
            WICPixelFormatGUID pf = kGuidWicBgra;
            if (SUCCEEDED(frame->SetPixelFormat(&pf)) &&
                SUCCEEDED(frame->WritePixels((UINT)th, (UINT)(tw * 4), (UINT)(tw * th * 4), (BYTE*)bits)) &&
                SUCCEEDED(frame->Commit()) &&
                SUCCEEDED(enc->Commit())) {
                HGLOBAL hg = nullptr;
                if (SUCCEEDED(GetHGlobalFromStream(memStrm.get(), &hg)) && hg) {
                    SIZE_T sz = GlobalSize(hg);
                    if (BYTE const* p = (BYTE const*)GlobalLock(hg)) {
                        if (sz > 0 && sz < (6u << 20)) b64 = Base64EncodeBytes(p, (size_t)sz);
                        GlobalUnlock(hg);
                    }
                }
            }
        }
        if (SUCCEEDED(hrCo)) CoUninitialize();
        DeleteObject(dib);
    }
    DeleteDC(mem);
    ReleaseDC(nullptr, scr);
    return b64;
}

// Fetches actual description & spoken captions/transcript for a YouTube video URL
// so follow-ups like "summarize the video" have real video content to summarize!
std::wstring FetchYouTubeVideoContext(std::wstring const& watchUrl) {
    if (watchUrl.find(L"youtube.com/watch?v=") == std::wstring::npos) return {};
    std::string html = HttpGetFullUrl(watchUrl, true);
    if (html.empty()) return {};

    std::wstring desc;
    size_t vdPos = html.find("\"videoDetails\":{");
    if (vdPos != std::string::npos) {
        ExtractJsonStringScoped(html, "shortDescription", vdPos, std::min(html.size(), vdPos + 16000), desc);
    }
    if (desc.size() > 1400) { desc.resize(1400); desc += L"..."; }

    // Pull spoken captions/transcript when available in ytInitialPlayerResponse
    std::wstring transcript;
    size_t ctPos = html.find("\"captionTracks\":[");
    if (ctPos != std::string::npos) {
        size_t ctEnd = std::min(html.size(), ctPos + 12000);
        std::wstring capUrl;
        size_t enPos = html.find("\"languageCode\":\"en", ctPos);
        if (enPos != std::string::npos && enPos < ctEnd) {
            size_t bSearch = (enPos > 800 && enPos - 800 > ctPos) ? (enPos - 800) : ctPos;
            ExtractJsonStringScoped(html, "baseUrl", bSearch, enPos + 400, capUrl);
        }
        if (capUrl.empty()) {
            ExtractJsonStringScoped(html, "baseUrl", ctPos, ctEnd, capUrl);
        }
        if (!capUrl.empty() && capUrl.rfind(L"http", 0) == 0) {
            std::string xml = HttpGetFullUrl(capUrl, true);
            if (!xml.empty()) {
                std::string plain;
                plain.reserve(4096);
                size_t p = 0;
                while (p < xml.size() && plain.size() < 4200) {
                    size_t t0 = xml.find("<text", p);
                    if (t0 == std::string::npos) break;
                    size_t gt = xml.find('>', t0);
                    if (gt == std::string::npos) break;
                    size_t t1 = xml.find("</text>", gt + 1);
                    if (t1 == std::string::npos) break;
                    std::string seg = xml.substr(gt + 1, t1 - (gt + 1));
                    auto replaceAll = [](std::string& s, char const* f, char const* r) {
                        size_t fl = strlen(f), rl = strlen(r), pos = 0;
                        while ((pos = s.find(f, pos)) != std::string::npos) { s.replace(pos, fl, r); pos += rl; }
                    };
                    replaceAll(seg, "&amp;#39;", "'");
                    replaceAll(seg, "&#39;", "'");
                    replaceAll(seg, "&quot;", "\"");
                    replaceAll(seg, "&amp;", "&");
                    replaceAll(seg, "&lt;", "<");
                    replaceAll(seg, "&gt;", ">");
                    replaceAll(seg, "\n", " ");
                    if (!seg.empty()) {
                        if (!plain.empty()) plain.push_back(' ');
                        plain += seg;
                    }
                    p = t1 + 7;
                }
                transcript = Utf8ToWide(plain);
                if (transcript.size() > 3400) { transcript.resize(3400); transcript += L"..."; }
            }
        }
    }

    if (desc.empty() && transcript.empty()) return {};
    std::wstring ctx;
    if (!desc.empty()) ctx += L"Description: " + desc;
    if (!transcript.empty()) {
        if (!ctx.empty()) ctx += L"\n";
        ctx += L"Transcript excerpt: " + transcript;
    }
    return ctx;
}

ChatResult ExecuteChatRequest(SiriProvider prov, std::wstring const& model, std::wstring const& apiKey,
                              std::vector<ChatTurn> const& history, std::wstring const& sysPrompt,
                              std::string const& screenB64Png = {}, std::string const& imgMime = "image/jpeg") {
    std::string effMime = imgMime.empty() ? std::string("image/jpeg") : imgMime;
    ULONGLONG t0 = GetTickCount64();
    auto const& pm = GetMeta(prov);
    std::wstring effModel = model.empty() ? std::wstring(pm.defaultModel) : model;
    std::string modelU8 = JsonEscapeUtf8(WideToUtf8(effModel));
    std::string sysU8 = WideToUtf8(
        !sysPrompt.empty()
            ? sysPrompt
            : (!screenB64Png.empty()
                ? L"You are a concise, helpful desktop AI assistant embedded inside macOS-style Spotlight on Windows. The user attached an image or screenshot. Directly analyze, identify, or answer questions about the attached image clearly and concisely (give exact names, sources, or details when identifying it). Never claim that an image preview or download card is displayed below your reply, because visual web cards are not automatically attached on image-input turns."
                : L"You are a concise, helpful desktop AI assistant embedded inside macOS-style Spotlight on Windows. Keep answers clear, direct, and easy to scan. When the user asks for photos, images, or videos, reply in 1-2 brief friendly sentences without listing raw URLs or markdown links, because visual photo and video cards are automatically displayed right below your reply. If the conversation history includes [Visual cards shown ...] or [Video context for ...], directly use those titles, descriptions, and transcript excerpts to summarize or answer follow-up questions without asking which video the user means when a video was already shown."));

    std::wstring host = pm.host;
    WORD port = 443;
    bool https = true;
    std::wstring path = pm.path;
    std::wstring headers = L"Content-Type: application/json\r\n";
    std::string body;

    if (prov == SiriProvider::Ollama) {
        std::wstring customP;
        ParseHostPort(g_settings.siriOllamaUrl, host, port, https, &customP);
        path = customP.empty() ? L"/v1/chat/completions" : customP;
    } else if (prov == SiriProvider::Custom) {
        std::wstring customP;
        ParseHostPort(g_settings.siriCustomUrl, host, port, https, &customP);
        path = customP.empty() ? L"/v1/chat/completions" : customP;
    }

    if (prov == SiriProvider::Gemini) {
        path = std::wstring(L"/v1beta/models/") + effModel + L":generateContent";
        headers += L"x-goog-api-key: " + apiKey + L"\r\n";
        body = "{\"systemInstruction\":{\"parts\":[{\"text\":\"" + JsonEscapeUtf8(sysU8) + "\"}]},\"contents\":[";
        bool first = true;
        for (size_t hi = 0; hi < history.size(); ++hi) {
            auto const& m = history[hi];
            if (!first) body += ",";
            first = false;
            bool attachImg = (!screenB64Png.empty() && m.isUser && hi + 1 == history.size());
            body += std::string("{\"role\":\"") + (m.isUser ? "user" : "model") +
                    "\",\"parts\":[{\"text\":\"" + JsonEscapeUtf8(WideToUtf8(m.text)) + "\"}";
            if (attachImg) body += ",{\"inline_data\":{\"mime_type\":\"" + effMime + "\",\"data\":\"" + screenB64Png + "\"}}";
            body += "]}";
        }
        body += "]}";
    } else if (prov == SiriProvider::Claude) {
        headers += L"x-api-key: " + apiKey + L"\r\n";
        headers += L"anthropic-version: 2023-06-01\r\n";
        body = "{\"model\":\"" + modelU8 + "\",\"max_tokens\":1024,\"system\":\"" +
               JsonEscapeUtf8(sysU8) + "\",\"messages\":[";
        bool first = true;
        for (size_t hi = 0; hi < history.size(); ++hi) {
            auto const& m = history[hi];
            if (!first) body += ",";
            first = false;
            bool attachImg = (!screenB64Png.empty() && m.isUser && hi + 1 == history.size());
            if (attachImg) {
                body += "{\"role\":\"user\",\"content\":[{\"type\":\"image\",\"source\":{\"type\":\"base64\",\"media_type\":\"" + effMime + "\",\"data\":\"" + screenB64Png +
                        "\"}},{\"type\":\"text\",\"text\":\"" + JsonEscapeUtf8(WideToUtf8(m.text)) + "\"}]}";
            } else {
                body += std::string("{\"role\":\"") + (m.isUser ? "user" : "assistant") +
                        "\",\"content\":\"" + JsonEscapeUtf8(WideToUtf8(m.text)) + "\"}";
            }
        }
        body += "]}";
    } else if (prov == SiriProvider::Perplexity) {
        headers += L"Authorization: Bearer " + apiKey + L"\r\n";
        std::string combined;
        for (auto const& m : history) {
            if (!combined.empty()) combined += "\n\n";
            combined += (m.isUser ? "User: " : "Assistant: ") + WideToUtf8(m.text);
        }
        body = "{\"model\":\"" + modelU8 + "\",\"instructions\":\"" + JsonEscapeUtf8(sysU8) +
               "\",\"input\":\"" + JsonEscapeUtf8(combined) + "\"}";
    } else {
        if (!apiKey.empty()) headers += L"Authorization: Bearer " + apiKey + L"\r\n";
        if (prov == SiriProvider::OpenRouter) {
            headers += L"HTTP-Referer: https://github.com/LineSpyLabs/MacShell\r\n"
                       L"X-Title: MacShell\r\n";
        }
        body = "{\"model\":\"" + modelU8 + "\",\"messages\":[{\"role\":\"system\",\"content\":\"" +
               JsonEscapeUtf8(sysU8) + "\"}";
        for (size_t hi = 0; hi < history.size(); ++hi) {
            auto const& m = history[hi];
            bool attachImg = (!screenB64Png.empty() && m.isUser && hi + 1 == history.size());
            if (attachImg) {
                body += ",{\"role\":\"user\",\"content\":[{\"type\":\"text\",\"text\":\"" + JsonEscapeUtf8(WideToUtf8(m.text)) +
                        "\"},{\"type\":\"image_url\",\"image_url\":{\"url\":\"data:" + effMime + ";base64," + screenB64Png + "\"}}]}";
            } else {
                body += std::string(",{\"role\":\"") + (m.isUser ? "user" : "assistant") +
                        "\",\"content\":\"" + JsonEscapeUtf8(WideToUtf8(m.text)) + "\"}";
            }
        }
        body += "]}";
    }

    DWORD status = 0;
    DWORD winErr = 0;
    std::string resp;
    bool netOk = HttpPostBytes(host, port, https, path, headers, body.data(), (DWORD)body.size(), status, resp, &winErr);
    // Automatic fallback for Gemini if primary model hits 429 quota, 404, or 503 overload!
    if (prov == SiriProvider::Gemini && netOk && (status == 429 || status == 404 || status == 503)) {
        static constexpr PCWSTR kGemFallbacks[] = {L"gemini-3.5-flash-lite", L"gemini-3.1-flash-lite", L"gemini-4-hydrogen"};
        for (PCWSTR fb : kGemFallbacks) {
            if (effModel == fb) continue;
            std::wstring fbPath = std::wstring(L"/v1beta/models/") + fb + L":generateContent";
            DWORD fbStatus = 0;
            std::string fbResp;
            if (HttpPostBytes(host, port, https, fbPath, headers, body.data(), (DWORD)body.size(), fbStatus, fbResp) &&
                fbStatus >= 200 && fbStatus < 300) {
                effModel = fb;
                status = fbStatus;
                resp = std::move(fbResp);
                break;
            }
        }
    }
    if (!netOk) {
        std::wstring msg = (prov == SiriProvider::Ollama)
                               ? L"Could not reach Ollama at " + g_settings.siriOllamaUrl +
                                     L". Make sure Ollama is running locally."
                               : (prov == SiriProvider::Custom)
                                     ? L"Could not reach Custom AI endpoint at " + g_settings.siriCustomUrl +
                                           L". Check the server URL, port, and model ID."
                                     : (L"Could not reach " + std::wstring(pm.displayName) +
                                  (winErr ? (L" (WinHTTP " + std::to_wstring(winErr) + L")") : L"") +
                                  L". Check firewall/VPN or retry.");
        return {false, msg, pm.shortName};
    }

    ULONGLONG ms = GetTickCount64() - t0;
    WCHAR latBuf[32]{};
    swprintf_s(latBuf, L"%.1fs", ms / 1000.0);
    std::wstring meta = std::wstring(pm.shortName) + L" · " + effModel + L" · " + latBuf;

    if (status < 200 || status >= 300) {
        if (status == 429) {
            return {false, L"Daily or minute rate limit reached on " + std::wstring(pm.shortName) +
                               L". Retry shortly, or click the model name above to switch provider.", meta};
        }
        if (status == 401 || status == 403) {
            return {false, L"Invalid or unauthorized API key for " + std::wstring(pm.shortName) +
                               L". Update it in Spotlight Settings.", meta};
        }
        std::string errMsg;
        ExtractJsonStringField(resp, "message", 0, errMsg);
        if (errMsg.size() > 160) errMsg.resize(157), errMsg += "...";
        std::wstring wErr = L"HTTP " + std::to_wstring(status);
        if (!errMsg.empty()) wErr += L": " + Utf8ToWide(errMsg);
        return {false, wErr, meta};
    }

    std::string extracted;
    if (prov == SiriProvider::Gemini) {
        size_t cand = resp.find("\"candidates\"");
        ExtractJsonStringField(resp, "text", cand == std::string::npos ? 0 : cand, extracted);
    } else if (prov == SiriProvider::Claude) {
        size_t cont = resp.find("\"content\"");
        ExtractJsonStringField(resp, "text", cont == std::string::npos ? 0 : cont, extracted);
    } else if (prov == SiriProvider::Perplexity) {
        size_t outPos = resp.find("\"output\"");
        if (!ExtractJsonStringField(resp, "text", outPos == std::string::npos ? 0 : outPos, extracted)) {
            size_t ch = resp.find("\"choices\"");
            ExtractJsonStringField(resp, "content", ch == std::string::npos ? 0 : ch, extracted);
        }
    } else {
        size_t ch = resp.find("\"choices\"");
        size_t msgPos = (ch != std::string::npos) ? resp.find("\"message\"", ch) : std::string::npos;
        ExtractJsonStringField(resp, "content", msgPos == std::string::npos ? 0 : msgPos, extracted);
    }

    if (extracted.empty()) {
        return {false, L"Empty response returned by " + std::wstring(pm.displayName) + L".", meta};
    }
    return {true, Utf8ToWide(extracted), meta};
}

// ---- Dynamic winmm.dll 16kHz Mono PCM Voice Capture + Whisper STT ----
#pragma pack(push, 1)
struct WaveFormatExSiri {
    WORD wFormatTag, nChannels;
    DWORD nSamplesPerSec, nAvgBytesPerSec;
    WORD nBlockAlign, wBitsPerSample, cbSize;
};
#pragma pack(pop)

struct WaveHdrSiri {
    LPSTR lpData;
    DWORD dwBufferLength, dwBytesRecorded;
    DWORD_PTR dwUser;
    DWORD dwFlags, dwLoops;
    WaveHdrSiri* lpNext;
    DWORD_PTR reserved;
};

using WaveInOpen_t = UINT(WINAPI*)(PHANDLE, UINT, WaveFormatExSiri const*, DWORD_PTR, DWORD_PTR, DWORD);
using WaveInPrep_t = UINT(WINAPI*)(HANDLE, WaveHdrSiri*, UINT);
using WaveInAdd_t = UINT(WINAPI*)(HANDLE, WaveHdrSiri*, UINT);
using WaveInStart_t = UINT(WINAPI*)(HANDLE);
using WaveInStop_t = UINT(WINAPI*)(HANDLE);
using WaveInReset_t = UINT(WINAPI*)(HANDLE);
using WaveInUnprep_t = UINT(WINAPI*)(HANDLE, WaveHdrSiri*, UINT);
using WaveInClose_t = UINT(WINAPI*)(HANDLE);

struct WinMmApi {
    HMODULE mod = nullptr;
    WaveInOpen_t Open = nullptr;
    WaveInPrep_t Prep = nullptr;
    WaveInAdd_t Add = nullptr;
    WaveInStart_t Start = nullptr;
    WaveInStop_t Stop = nullptr;
    WaveInReset_t Reset = nullptr;
    WaveInUnprep_t Unprep = nullptr;
    WaveInClose_t Close = nullptr;
    bool ok = false;
};

WinMmApi const& GetWinMm() {
    static WinMmApi api = [] {
        WinMmApi a{};
        a.mod = LoadLibraryExW(L"winmm.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!a.mod) return a;
        a.Open = (WaveInOpen_t)GetProcAddress(a.mod, "waveInOpen");
        a.Prep = (WaveInPrep_t)GetProcAddress(a.mod, "waveInPrepareHeader");
        a.Add = (WaveInAdd_t)GetProcAddress(a.mod, "waveInAddBuffer");
        a.Start = (WaveInStart_t)GetProcAddress(a.mod, "waveInStart");
        a.Stop = (WaveInStop_t)GetProcAddress(a.mod, "waveInStop");
        a.Reset = (WaveInReset_t)GetProcAddress(a.mod, "waveInReset");
        a.Unprep = (WaveInUnprep_t)GetProcAddress(a.mod, "waveInUnprepareHeader");
        a.Close = (WaveInClose_t)GetProcAddress(a.mod, "waveInClose");
        a.ok = a.Open && a.Prep && a.Add && a.Start && a.Stop && a.Reset && a.Unprep && a.Close;
        return a;
    }();
    return api;
}

std::atomic<bool> g_recStopReq = false;
std::atomic<bool> g_recCancelReq = false;
std::atomic<bool> g_heardSpeech = false;
std::atomic<float> g_audioLevel = 0.0f;

std::vector<BYTE> BuildWavFile(std::vector<int16_t> const& pcm) {
    DWORD dataBytes = (DWORD)(pcm.size() * sizeof(int16_t));
    std::vector<BYTE> wav(44 + dataBytes, 0);
    memcpy(wav.data() + 0, "RIFF", 4);
    DWORD riffSz = 36 + dataBytes;
    memcpy(wav.data() + 4, &riffSz, 4);
    memcpy(wav.data() + 8, "WAVEfmt ", 8);
    DWORD fmtSz = 16; memcpy(wav.data() + 16, &fmtSz, 4);
    WORD pcmTag = 1, ch = 1, align = 2, bits = 16;
    DWORD rate = 16000, bps = 32000;
    memcpy(wav.data() + 20, &pcmTag, 2);
    memcpy(wav.data() + 22, &ch, 2);
    memcpy(wav.data() + 24, &rate, 4);
    memcpy(wav.data() + 28, &bps, 4);
    memcpy(wav.data() + 32, &align, 2);
    memcpy(wav.data() + 34, &bits, 2);
    memcpy(wav.data() + 36, "data", 4);
    memcpy(wav.data() + 40, &dataBytes, 4);
    if (dataBytes > 0) memcpy(wav.data() + 44, pcm.data(), dataBytes);
    return wav;
}

void ResolveVoiceLangSpec(std::string& outIso, std::string& outBcp47, std::string& outName) {
    outIso.clear();
    outBcp47.clear();
    outName.clear();
    std::wstring pref = g_settings.siriVoiceLang;
    if (pref == L"en" || pref == L"en-IN") {
        outIso = "en";
        outBcp47 = "en";
        outName = "English";
    } else if (pref == L"system") {
        WCHAR loc[LOCALE_NAME_MAX_LENGTH]{};
        if (GetUserDefaultLocaleName(loc, LOCALE_NAME_MAX_LENGTH) > 1) {
            std::string bcp = WideToUtf8(loc);
            outBcp47 = bcp;
            size_t dash = bcp.find('-');
            std::string iso = (dash == std::string::npos) ? bcp : bcp.substr(0, dash);
            for (char& c : iso) c = (char)tolower((unsigned char)c);
            if (iso.size() >= 2 && iso.size() <= 3) outIso = iso;
            WCHAR engName[128]{};
            if (GetLocaleInfoEx(loc, LOCALE_SENGLISHLANGUAGENAME, engName, ARRAYSIZE(engName)) > 1) {
                outName = WideToUtf8(engName);
            }
        }
    } else if (pref == L"custom") {
        std::wstring raw = g_settings.siriVoiceLangCustom;
        while (!raw.empty() && iswspace(raw.front())) raw.erase(raw.begin());
        while (!raw.empty() && iswspace(raw.back())) raw.pop_back();
        if (!raw.empty()) {
            std::string u8 = WideToUtf8(raw);
            outName = u8;
            bool isIso2 = (u8.size() == 2 && isalpha((unsigned char)u8[0]) && isalpha((unsigned char)u8[1]));
            bool isBcp = (u8.size() == 5 && u8[2] == '-' &&
                          isalpha((unsigned char)u8[0]) && isalpha((unsigned char)u8[1]) &&
                          isalpha((unsigned char)u8[3]) && isalpha((unsigned char)u8[4]));
            if (isIso2) {
                std::string lo = u8;
                for (char& c : lo) c = (char)tolower((unsigned char)c);
                outIso = lo;
                outBcp47 = lo;
            } else if (isBcp) {
                std::string lo = u8.substr(0, 2);
                for (char& c : lo) c = (char)tolower((unsigned char)c);
                outIso = lo;
                outBcp47 = u8;
            }
        }
    }
}

bool RecordAndTranscribeVoice(SiriVoiceEngine eng, std::wstring const& apiKey,
                              std::wstring& outText, std::wstring& outErr,
                              std::function<void()> onTranscribing = nullptr,
                              std::function<void(std::wstring const&)> onPartial = nullptr) {
    outText.clear();
    outErr.clear();
    auto const& mm = GetWinMm();
    if (!mm.ok) { outErr = L"Audio capture unavailable"; return false; }

    std::string isoLang, bcpLang, langName;
    ResolveVoiceLangSpec(isoLang, bcpLang, langName);

    // Optional live WebSocket streaming to Gemini Transcribe Live 1 (reuses Gemini key, live interim captions!)
    struct LiveWsCtx {
        HInet sess = nullptr, conn = nullptr, ws = nullptr;
        HANDLE recvThread = nullptr;
        std::atomic<bool> ready{false};
        std::atomic<bool> failed{false};
        std::atomic<bool> done{false};
        std::atomic<bool> stop{false};
        std::mutex mu;
        std::wstring latestText;
        std::function<void(std::wstring const&)> onPartialCb;
        ~LiveWsCtx() {
            auto const& wh = GetWinHttp();
            if (wh.CloseHandle) {
                if (ws)   { wh.CloseHandle(ws);   ws = nullptr; }
                if (conn) { wh.CloseHandle(conn); conn = nullptr; }
                if (sess) { wh.CloseHandle(sess); sess = nullptr; }
            }
        }
    };
    auto live = std::make_shared<LiveWsCtx>();
    live->onPartialCb = onPartial;
    bool tryLiveWs = (eng == SiriVoiceEngine::GeminiAudio && GetWinHttp().wsOk && !apiKey.empty());
    if (tryLiveWs) {
        auto const& wh = GetWinHttp();
        live->sess = wh.Open(L"MacShell/1.9", 4, nullptr, nullptr, 0);
        if (!live->sess) live->sess = wh.Open(L"MacShell/1.9", 0, nullptr, nullptr, 0);
        if (live->sess) {
            if (wh.SetTimeouts) wh.SetTimeouts(live->sess, 3500, 3500, 5000, 5000);
            live->conn = wh.Connect(live->sess, L"generativelanguage.googleapis.com", 443, 0);
            HInet req = live->conn
                            ? wh.OpenRequest(live->conn, L"GET",
                                             L"/ws/google.ai.generativelanguage.v1beta.GenerativeService.BidiGenerateContent",
                                             nullptr, nullptr, nullptr, 0x00800000u)
                            : nullptr;
            if (req) {
                std::wstring hdr = L"x-goog-api-key: " + apiKey + L"\r\n";
                wh.AddHeaders(req, hdr.c_str(), (DWORD)-1, 0x20000000u);
                if (wh.SetOption(req, 114 /*WINHTTP_OPTION_UPGRADE_TO_WEB_SOCKET*/, nullptr, 0) &&
                    wh.SendRequest(req, nullptr, 0, nullptr, 0, 0, 0) &&
                    wh.ReceiveResponse(req, nullptr)) {
                    live->ws = wh.WsUpgrade(req, 0);
                }
                wh.CloseHandle(req);
            }
        }
        if (live->ws) {
            std::string setup = "{\"setup\":{\"model\":\"models/gemini-transcribe-live-1\","
                                "\"generationConfig\":{\"responseModalities\":[\"TEXT\"]},"
                                "\"realtimeInputConfig\":{\"automaticActivityDetection\":{\"disabled\":true}},"
                                "\"inputAudioTranscription\":{\"mode\":\"SMART\"";
            if (!bcpLang.empty()) {
                setup += ",\"languageCodes\":[\"" + JsonEscapeUtf8(bcpLang) + "\"]";
            }
            setup += "}}}";
            DWORD se = wh.WsSend(live->ws, 2 /*UTF8_MESSAGE*/, (PVOID)setup.data(), (DWORD)setup.size());
            if (se == ERROR_SUCCESS && !g_unloading.load(std::memory_order_acquire)) {
                auto* ctxPtr = new std::shared_ptr<LiveWsCtx>(live);
                g_detachedWorkers.fetch_add(1, std::memory_order_acq_rel);
                live->recvThread = CreateThread(nullptr, 0, [](LPVOID p) -> DWORD {
                    std::unique_ptr<std::shared_ptr<LiveWsCtx>> holder((std::shared_ptr<LiveWsCtx>*)p);
                    struct WorkerGuard {
                        ~WorkerGuard() { g_detachedWorkers.fetch_sub(1, std::memory_order_acq_rel); }
                    } wGuard;
                    auto ctx = *holder;
                    auto const& wh = GetWinHttp();
                    std::string msgBuf;
                    std::vector<char> chunk(8192);
                    while (!ctx->stop.load() && !g_unloading) {
                        DWORD got = 0, bType = 0;
                        DWORD rc = wh.WsRecv(ctx->ws, chunk.data(), (DWORD)chunk.size(), &got, &bType);
                        if (rc != ERROR_SUCCESS || bType == 4 /*CLOSE*/) {
                            ctx->failed = true;
                            break;
                        }
                        if (got > 0 && (bType == 2 || bType == 3 || bType == 0 || bType == 1)) {
                            msgBuf.append(chunk.data(), got);
                        }
                        if (bType == 2 /*UTF8_MESSAGE*/ || bType == 0 /*BIN_MESSAGE*/) {
                            if (msgBuf.find("\"setupComplete\"") != std::string::npos) {
                                ctx->ready = true;
                            }
                            size_t itPos = msgBuf.find("\"inputTranscription\"");
                            if (itPos != std::string::npos) {
                                std::string tChunk;
                                if (ExtractJsonStringField(msgBuf, "text", itPos, tChunk) && !tChunk.empty()) {
                                    std::wstring wChunk = Utf8ToWide(tChunk);
                                    while (!wChunk.empty() && iswspace(wChunk.front())) wChunk.erase(wChunk.begin());
                                    while (!wChunk.empty() && iswspace(wChunk.back())) wChunk.pop_back();
                                    if (!wChunk.empty()) {
                                        std::wstring snap;
                                        {
                                            std::lock_guard lk(ctx->mu);
                                            ctx->latestText = wChunk;
                                            snap = wChunk;
                                        }
                                        if (ctx->onPartialCb) ctx->onPartialCb(snap);
                                    }
                                }
                            }
                            if (msgBuf.find("\"turnComplete\"") != std::string::npos) {
                                ctx->done = true;
                            }
                            msgBuf.clear();
                        }
                    }
                    return 0;
                }, ctxPtr, 0, nullptr);
                if (!live->recvThread) {
                    delete ctxPtr;
                    g_detachedWorkers.fetch_sub(1, std::memory_order_acq_rel);
                    live->failed = true;
                }
            } else {
                live->failed = true;
            }
        } else {
            live->failed = true;
        }
    }

    auto shutdownLiveWs = [&]() {
        live->stop = true;
        auto const& wh = GetWinHttp();
        // Per WinHTTP concurrency rules on synchronous handles: WinHttpWebSocketShutdown is send-side
        // and safe to call concurrently while recvThread is in WinHttpWebSocketReceive; WinHttpCloseHandle
        // must only run after recvThread has exited (guaranteed by joining or via ~LiveWsCtx).
        if (live->ws) {
            if (live->recvThread && wh.WsShutdown) {
                wh.WsShutdown(live->ws, 1000, nullptr, 0);
            } else if (!live->recvThread && wh.WsClose) {
                wh.WsClose(live->ws, 1000, nullptr, 0);
            }
        }
        if (live->recvThread) {
            DWORD wr = WaitForSingleObject(live->recvThread, 5500);
            CloseHandle(live->recvThread);
            live->recvThread = nullptr;
            if (wr != WAIT_OBJECT_0) {
                // Defer WinHttpCloseHandle to ~LiveWsCtx() once recvThread drops the last shared_ptr
                return;
            }
        }
        if (live->ws)   { wh.CloseHandle(live->ws);   live->ws = nullptr; }
        if (live->conn) { wh.CloseHandle(live->conn); live->conn = nullptr; }
        if (live->sess) { wh.CloseHandle(live->sess); live->sess = nullptr; }
    };

    WaveFormatExSiri fmt{1, 1, 16000, 32000, 2, 16, 0};
    HANDLE hWave = nullptr;
    if (mm.Open(&hWave, (UINT)-1, &fmt, 0, 0, 0) != 0 || !hWave) {
        shutdownLiveWs();
        outErr = L"No microphone found";
        return false;
    }

    constexpr int kBufSamples = 800; // 50ms @ 16kHz -> snappy 20Hz live meter & clean chunking
    constexpr int kNumBufs = 4;
    std::array<std::vector<int16_t>, kNumBufs> bufs;
    std::array<WaveHdrSiri, kNumBufs> hdrs{};
    for (int i = 0; i < kNumBufs; ++i) {
        bufs[i].resize(kBufSamples, 0);
        hdrs[i].lpData = (LPSTR)bufs[i].data();
        hdrs[i].dwBufferLength = kBufSamples * sizeof(int16_t);
        mm.Prep(hWave, &hdrs[i], sizeof(WaveHdrSiri));
        mm.Add(hWave, &hdrs[i], sizeof(WaveHdrSiri));
    }

    g_recStopReq = false;
    g_recCancelReq = false;
    g_heardSpeech = false;
    g_audioLevel = 0.0f;
    mm.Start(hWave);

    std::vector<int16_t> pcm;
    pcm.reserve(16000 * 8);
    // 400ms pre-roll ring buffer so the start of the first word is NEVER chopped off!
    std::vector<int16_t> preRoll;
    preRoll.reserve(6400);
    std::vector<int16_t> wsAccum;
    wsAccum.reserve(3200);
    bool wsActivityStarted = false;

    ULONGLONG tStart = GetTickCount64();
    ULONGLONG lastVoiceMs = tStart;
    bool heardSpeech = false;
    size_t lastSpeechSample = 0;
    float ambientRms = 0.008f;
    int ambientFrames = 0;
    float autoGainRef = 0.032f; // Live AGC so normal speech drives full orb zoom & liquid wobble!
    // 80 Hz single-pole high-pass filter state (strips fan/AC/mic DC rumble)
    float hpPrevIn = 0.0f, hpPrevOut = 0.0f;
    constexpr float kHpAlpha = 0.969f;

    while (!g_recStopReq.load() && !g_recCancelReq.load() && !g_unloading) {
        ULONGLONG now = GetTickCount64();
        if (now - tStart > 16000) break;
        if (heardSpeech && (now - lastVoiceMs > 1250)) break;
        if (!heardSpeech && (now - tStart > 6000)) break;
        bool anyDone = false;
        for (int i = 0; i < kNumBufs; ++i) {
            if (hdrs[i].dwFlags & 0x01) {
                anyDone = true;
                size_t gotSamples = hdrs[i].dwBytesRecorded / sizeof(int16_t);
                std::vector<int16_t> cleanChunk(gotSamples);
                double sumSq = 0.0;
                for (size_t s = 0; s < gotSamples; ++s) {
                    float x = (float)bufs[i][s] / 32768.0f;
                    float y = kHpAlpha * (hpPrevOut + x - hpPrevIn);
                    hpPrevIn = x;
                    hpPrevOut = y;
                    sumSq += (double)y * (double)y;
                    cleanChunk[s] = (int16_t)std::clamp((int)std::lround(y * 32767.0f), -32767, 32767);
                }
                float rms = gotSamples ? (float)std::sqrt(sumSq / gotSamples) : 0.0f;
                if (!heardSpeech && ambientFrames < 4) {
                    ambientRms = (ambientFrames == 0) ? rms : (ambientRms * 0.65f + rms * 0.35f);
                    ambientFrames++;
                }
                float speechRmsThresh = std::clamp(std::max(0.011f, ambientRms * 2.15f), 0.011f, 0.065f);
                // Live AGC meter: fast attack, gentle decay, silent below noise floor -> dramatic orb zoom/wobble when talking, calm in silence!
                float voiceExcess = std::max(0.0f, rms - ambientRms * 1.15f);
                if (voiceExcess > autoGainRef) autoGainRef = autoGainRef * 0.35f + voiceExcess * 0.65f;
                else autoGainRef = std::max(0.024f, autoGainRef * 0.978f);
                float visLevel = (voiceExcess > 0.0025f)
                                     ? std::clamp(std::pow(voiceExcess / std::max(0.022f, autoGainRef), 0.72f), 0.0f, 1.0f)
                                     : 0.0f;
                g_audioLevel.store(visLevel, std::memory_order_relaxed);

                if (rms > speechRmsThresh) {
                    if (!heardSpeech) {
                        heardSpeech = true;
                        g_heardSpeech = true;
                        if (!preRoll.empty()) {
                            pcm.insert(pcm.end(), preRoll.begin(), preRoll.end());
                            wsAccum.insert(wsAccum.end(), preRoll.begin(), preRoll.end());
                            preRoll.clear();
                        }
                    }
                    lastVoiceMs = now;
                }
                if (heardSpeech) {
                    if (pcm.size() + gotSamples <= 16000 * 16) {
                        pcm.insert(pcm.end(), cleanChunk.begin(), cleanChunk.end());
                    }
                    if (rms > speechRmsThresh) lastSpeechSample = pcm.size();
                    if (live->ws && !live->failed.load() && live->ready.load()) {
                        if (!wsActivityStarted) {
                            static const char kActStart[] = "{\"realtimeInput\":{\"activityStart\":{}}}";
                            if (GetWinHttp().WsSend(live->ws, 2, (PVOID)kActStart, (DWORD)(sizeof(kActStart) - 1)) == ERROR_SUCCESS) {
                                wsActivityStarted = true;
                            } else {
                                live->failed = true;
                            }
                        }
                        if (wsActivityStarted && !live->failed.load()) {
                            wsAccum.insert(wsAccum.end(), cleanChunk.begin(), cleanChunk.end());
                            if (wsAccum.size() >= 1600) {
                                std::string b64 = Base64EncodeBytes(reinterpret_cast<BYTE const*>(wsAccum.data()),
                                                                    wsAccum.size() * sizeof(int16_t));
                                std::string pkt = "{\"realtimeInput\":{\"audio\":{\"mimeType\":\"audio/pcm;rate=16000\",\"data\":\"" + b64 + "\"}}}";
                                if (GetWinHttp().WsSend(live->ws, 2, (PVOID)pkt.data(), (DWORD)pkt.size()) != ERROR_SUCCESS) {
                                    live->failed = true;
                                }
                                wsAccum.clear();
                            }
                        }
                    }
                } else {
                    preRoll.insert(preRoll.end(), cleanChunk.begin(), cleanChunk.end());
                    if (preRoll.size() > 6400) preRoll.erase(preRoll.begin(), preRoll.begin() + (ptrdiff_t)(preRoll.size() - 6400));
                }

                hdrs[i].dwFlags &= ~0x01u;
                mm.Add(hWave, &hdrs[i], sizeof(WaveHdrSiri));
            }
        }
        if (!anyDone) Sleep(10);
    }

    g_audioLevel = 0.0f;
    mm.Stop(hWave);
    mm.Reset(hWave);
    for (int i = 0; i < kNumBufs; ++i) mm.Unprep(hWave, &hdrs[i], sizeof(WaveHdrSiri));
    mm.Close(hWave);

    if (g_recCancelReq.load() || !heardSpeech || pcm.size() < 2400) {
        shutdownLiveWs();
        outErr = L"No speech detected";
        return false;
    }

    if (onTranscribing) onTranscribing();

    // Flush final live WebSocket audio & wait briefly for Gemini Transcribe Live 1 final transcript
    std::wstring liveTx;
    if (live->ws && wsActivityStarted && !live->failed.load()) {
        if (!wsAccum.empty()) {
            std::string b64 = Base64EncodeBytes(reinterpret_cast<BYTE const*>(wsAccum.data()),
                                                wsAccum.size() * sizeof(int16_t));
            std::string pkt = "{\"realtimeInput\":{\"audio\":{\"mimeType\":\"audio/pcm;rate=16000\",\"data\":\"" + b64 + "\"}}}";
            GetWinHttp().WsSend(live->ws, 2, (PVOID)pkt.data(), (DWORD)pkt.size());
            wsAccum.clear();
        }
        static const char kActEnd[] = "{\"realtimeInput\":{\"activityEnd\":{}}}";
        GetWinHttp().WsSend(live->ws, 2, (PVOID)kActEnd, (DWORD)(sizeof(kActEnd) - 1));
        ULONGLONG waitUntil = GetTickCount64() + 1800;
        while (!live->done.load() && !live->failed.load() && !g_unloading && GetTickCount64() < waitUntil) {
            Sleep(25);
        }
        std::lock_guard lk(live->mu);
        liveTx = live->latestText;
    }
    shutdownLiveWs();

    if (!liveTx.empty()) {
        outText = std::move(liveTx);
        while (!outText.empty() && iswspace(outText.front())) outText.erase(outText.begin());
        while (!outText.empty() && iswspace(outText.back())) outText.pop_back();
        return !outText.empty();
    }

    // Trim trailing dead silence (keeping ~220ms tail) & peak-normalize for REST Gemini/Whisper STT
    if (lastSpeechSample > 0 && lastSpeechSample + 3500 < pcm.size()) {
        pcm.resize(std::min(pcm.size(), lastSpeechSample + 3500));
    }
    int maxAbs = 0;
    for (int16_t s : pcm) {
        int a = std::abs((int)s);
        if (a > maxAbs) maxAbs = a;
    }
    if (maxAbs > 160 && maxAbs < 23000) {
        float gain = std::min(7.5f, 26500.0f / (float)maxAbs);
        for (int16_t& s : pcm) {
            s = (int16_t)std::clamp((int)std::lround((float)s * gain), -32767, 32767);
        }
    }

    auto wav = BuildWavFile(pcm);
    std::string hintPrompt;
    if (!langName.empty()) {
        hintPrompt = "Clear natural " + langName + " desktop voice query or app command.";
    }

    std::string tx;
    if (eng == SiriVoiceEngine::GeminiAudio) {
        std::string b64Wav = Base64EncodeBytes(wav.data(), wav.size());
        std::string gPrompt = "Transcribe the spoken audio accurately into clean plain text only (no quotes, no markdown, no explanation). Preserve natural punctuation.";
        if (!langName.empty()) {
            gPrompt += " The speaker is speaking " + langName + ".";
        }
        std::string gBody = "{\"contents\":[{\"role\":\"user\",\"parts\":[{\"text\":\"" +
                            JsonEscapeUtf8(gPrompt) + "\"},{\"inline_data\":{\"mime_type\":\"audio/wav\",\"data\":\"" +
                            b64Wav + "\"}}]}]}";
        std::wstring gHdr = L"Content-Type: application/json\r\nx-goog-api-key: " + apiKey + L"\r\n";
        // Prioritize gemini-3.1-flash-lite (lowest audio WER) -> gemini-3.8-flash; never gemini-3.5-flash-lite for STT!
        std::vector<std::wstring> gModels = {L"gemini-3.1-flash-lite", L"gemini-3.8-flash", L"gemini-2.5-flash"};
        DWORD status = 0;
        std::string resp;
        bool sttOk = false;
        for (auto const& gm : gModels) {
            std::wstring gPath = L"/v1beta/models/" + gm + L":generateContent";
            status = 0; resp.clear();
            if (HttpPostBytes(L"generativelanguage.googleapis.com", 443, true, gPath, gHdr,
                              gBody.data(), (DWORD)gBody.size(), status, resp) &&
                status >= 200 && status < 300) {
                sttOk = true;
                break;
            }
            if (status != 429 && status != 404 && status != 503) break;
        }
        if (!sttOk) {
            outErr = (status == 429)
                         ? L"Gemini Audio rate limit reached — retry in a moment"
                         : L"Gemini Audio failed (HTTP " + std::to_wstring(status) + L")";
            return false;
        }
        size_t cand = resp.find("\"candidates\"");
        if (!ExtractJsonStringField(resp, "text", cand == std::string::npos ? 0 : cand, tx) || tx.empty()) {
            outErr = L"Empty transcript returned";
            return false;
        }
    } else {
        std::string boundary = "----MacDockSiriWav9821";
        bool isCustom = (eng == SiriVoiceEngine::CustomWhisper);
        bool isOpenAi = (eng == SiriVoiceEngine::OpenAIWhisper || eng == SiriVoiceEngine::OpenAITranscribe);
        std::string model = isCustom ? WideToUtf8(g_settings.siriVoiceModel)
                          : (eng == SiriVoiceEngine::OpenAITranscribe) ? "gpt-4o-transcribe"
                          : (eng == SiriVoiceEngine::OpenAIWhisper)    ? "gpt-4o-mini-transcribe"
                          : (eng == SiriVoiceEngine::GroqWhisperV3)    ? "whisper-large-v3"
                                                                       : "whisper-large-v3-turbo";
        std::string pre;
        if (!model.empty()) {
            pre += "--" + boundary + "\r\n"
                   "Content-Disposition: form-data; name=\"model\"\r\n\r\n" + model + "\r\n";
        }
        if (isCustom) {
            pre += "--" + boundary + "\r\n"
                   "Content-Disposition: form-data; name=\"response_format\"\r\n\r\njson\r\n";
        }
        if (!isoLang.empty()) {
            pre += "--" + boundary + "\r\n"
                   "Content-Disposition: form-data; name=\"language\"\r\n\r\n" + isoLang + "\r\n";
        }
        if (!hintPrompt.empty()) {
            pre += "--" + boundary + "\r\n"
                   "Content-Disposition: form-data; name=\"prompt\"\r\n\r\n" + hintPrompt + "\r\n";
        }
        pre += "--" + boundary + "\r\n"
               "Content-Disposition: form-data; name=\"file\"; filename=\"voice.wav\"\r\n"
               "Content-Type: audio/wav\r\n\r\n";
        std::string post = "\r\n--" + boundary + "--\r\n";
        std::vector<BYTE> body;
        body.reserve(pre.size() + wav.size() + post.size());
        body.insert(body.end(), pre.begin(), pre.end());
        body.insert(body.end(), wav.begin(), wav.end());
        body.insert(body.end(), post.begin(), post.end());

        std::wstring host = isOpenAi ? L"api.openai.com" : L"api.groq.com";
        WORD port = 443;
        bool https = true;
        std::wstring path = isOpenAi ? L"/v1/audio/transcriptions" : L"/openai/v1/audio/transcriptions";
        if (isCustom) {
            std::wstring cp;
            ParseHostPort(g_settings.siriVoiceUrl, host, port, https, &cp);
            path = cp.empty() ? L"/inference" : cp;
        }
        std::wstring headers;
        if (!apiKey.empty()) headers += L"Authorization: Bearer " + apiKey + L"\r\n";
        headers += L"Content-Type: multipart/form-data; boundary=" + Utf8ToWide(boundary) + L"\r\n";
        DWORD status = 0;
        std::string resp;
        if (!HttpPostBytes(host, port, https, path, headers, body.data(), (DWORD)body.size(), status, resp) ||
            status < 200 || status >= 300) {
            std::string em;
            ExtractJsonStringField(resp, "message", 0, em);
            if (isCustom && status == 0) {
                outErr = L"Could not reach Custom Whisper server at " + g_settings.siriVoiceUrl;
            } else {
                outErr = L"Voice STT failed (HTTP " + std::to_wstring(status) + L")" +
                         (em.empty() ? L"" : L": " + Utf8ToWide(em));
            }
            return false;
        }
        if (!ExtractJsonStringField(resp, "text", 0, tx) || tx.empty()) {
            if (isCustom && !resp.empty() && resp.find('{') == std::string::npos) {
                tx = resp;
            } else {
                outErr = L"Empty transcript returned";
                return false;
            }
        }
    }
    outText = Utf8ToWide(tx);
    while (!outText.empty() && iswspace(outText.front())) outText.erase(outText.begin());
    while (!outText.empty() && iswspace(outText.back())) outText.pop_back();
    return !outText.empty();
}

// ---- Headless In-Process Windows SAPI Dictation + Core Audio Mic Peak Meter ----
// Runs completely natively inside the Siri Voice Sphere Orb — ZERO Microsoft Win+H popup!
constexpr CLSID kClsidSpInprocSiri   = {0x41b89b6b, 0x9399, 0x11d2, {0x96, 0x23, 0x00, 0xc0, 0x4f, 0x8e, 0xe6, 0x28}};
constexpr CLSID kClsidSpAudioInSiri  = {0xcf3d2e50, 0x53f2, 0x11d2, {0x96, 0x0c, 0x00, 0xc0, 0x4f, 0x8e, 0xe6, 0x28}};
constexpr CLSID kClsidSpCategorySiri = {0xa910187f, 0x0c7a, 0x45ac, {0x92, 0xcc, 0x59, 0xed, 0xaf, 0xb7, 0x7b, 0x53}};
constexpr CLSID kClsidMMDevEnumSiri  = {0xBCDE0395, 0xE52F, 0x467C, {0x8E, 0x3D, 0xC4, 0x57, 0x92, 0x91, 0x69, 0x2E}};
constexpr IID   kIidMMDevEnumSiri    = {0xA95664D2, 0x9614, 0x4F35, {0xA7, 0x46, 0xDE, 0x8D, 0xB6, 0x36, 0x17, 0xE6}};
constexpr IID   kIidAudioMeterSiri   = {0xC02216F6, 0x8C67, 0x4B5B, {0x9D, 0x00, 0xD0, 0x08, 0xE7, 0x3E, 0x00, 0x64}};

struct IAudioMeterMinSiri : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetPeakValue(float* peak) = 0;
};

template <typename T>
class SiriComPtr {
public:
    SiriComPtr() = default;
    ~SiriComPtr() { Reset(); }
    SiriComPtr(SiriComPtr const&) = delete;
    SiriComPtr& operator=(SiriComPtr const&) = delete;
    SiriComPtr(SiriComPtr&& o) noexcept : p_(o.p_) { o.p_ = nullptr; }
    SiriComPtr& operator=(SiriComPtr&& o) noexcept {
        if (this != std::addressof(o)) { Reset(); p_ = o.p_; o.p_ = nullptr; }
        return *this;
    }
    void Reset(T* ptr = nullptr) { if (p_) p_->Release(); p_ = ptr; }
    T* Get() const { return p_; }
    T* operator->() const { return p_; }
    explicit operator bool() const { return p_ != nullptr; }
    T** Put() { Reset(); return &p_; }
private:
    T* p_ = nullptr;
};

bool RecordSapiDictation(std::function<void(std::wstring const&)> onPartial,
                         std::wstring& outText, std::wstring& outErr) {
    outText.clear();
    outErr.clear();
    HRESULT hrCo = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    g_recStopReq = false;
    g_recCancelReq = false;
    g_heardSpeech = false;
    g_audioLevel = 0.0f;

    // 1. Reliable real-time 16kHz winmm RMS mic amplitude sampler with auto-gain (fallback to CoreAudio meter)
    auto const& mm = GetWinMm();
    HANDLE hWave = nullptr;
    constexpr int kMeterSamples = 640; // 40ms @ 16kHz -> snappy 25Hz mic reactivity!
    constexpr int kMeterBufs = 3;
    std::array<std::vector<int16_t>, kMeterBufs> mBufs;
    std::array<WaveHdrSiri, kMeterBufs> mHdrs{};
    bool waveMeterOk = false;
    if (mm.ok) {
        WaveFormatExSiri fmt{1, 1, 16000, 32000, 2, 16, 0};
        if (mm.Open(&hWave, (UINT)-1, &fmt, 0, 0, 0) == 0 && hWave) {
            for (int i = 0; i < kMeterBufs; ++i) {
                mBufs[i].resize(kMeterSamples, 0);
                mHdrs[i].lpData = (LPSTR)mBufs[i].data();
                mHdrs[i].dwBufferLength = kMeterSamples * sizeof(int16_t);
                mm.Prep(hWave, &mHdrs[i], sizeof(WaveHdrSiri));
                mm.Add(hWave, &mHdrs[i], sizeof(WaveHdrSiri));
            }
            mm.Start(hWave);
            waveMeterOk = true;
        }
    }

    SiriComPtr<IAudioMeterMinSiri> meter;
    if (!waveMeterOk) {
        SiriComPtr<IMMDeviceEnumerator> en;
        SiriComPtr<IMMDevice> dev;
        if (SUCCEEDED(CoCreateInstance(kClsidMMDevEnumSiri, nullptr, CLSCTX_INPROC_SERVER,
                                       kIidMMDevEnumSiri, reinterpret_cast<void**>(en.Put()))) &&
            SUCCEEDED(en->GetDefaultAudioEndpoint(eCapture, eConsole, dev.Put()))) {
            dev->Activate(kIidAudioMeterSiri, CLSCTX_INPROC_SERVER, nullptr, reinterpret_cast<void**>(meter.Put()));
        }
    }

    SiriComPtr<ISpObjectToken> token;
    {
        SiriComPtr<ISpObjectTokenCategory> cat;
        if (SUCCEEDED(CoCreateInstance(kClsidSpCategorySiri, nullptr, CLSCTX_ALL,
                                       __uuidof(ISpObjectTokenCategory), reinterpret_cast<void**>(cat.Put()))) &&
            SUCCEEDED(cat->SetId(L"HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft\\Speech\\Recognizers", FALSE))) {
            std::vector<std::wstring> filters;
            if (g_settings.siriVoiceLang == L"en") {
                filters = {L"Language=409", L"Language=809", L""};
            } else {
                WCHAR langHex[32]{};
                swprintf_s(langHex, L"Language=%X", (unsigned)GetUserDefaultUILanguage());
                filters = {langHex, L""};
            }
            for (auto const& f : filters) {
                SiriComPtr<IEnumSpObjectTokens> en;
                if (SUCCEEDED(cat->EnumTokens(f.empty() ? nullptr : f.c_str(), nullptr, en.Put())) && en &&
                    en->Next(1, token.Put(), nullptr) == S_OK && token) {
                    break;
                }
                token.Reset();
            }
        }
    }

    SiriComPtr<ISpRecognizer> rec;
    SiriComPtr<IUnknown> audio;
    SiriComPtr<ISpRecoContext> ctx;
    SiriComPtr<ISpRecoGrammar> gram;
    constexpr ULONGLONG kMask = (1ULL << SPEI_RECOGNITION) | (1ULL << SPEI_HYPOTHESIS) |
                                (1ULL << SPEI_RESERVED1) | (1ULL << SPEI_RESERVED2);
    bool sapiOk = token &&
        SUCCEEDED(CoCreateInstance(kClsidSpInprocSiri, nullptr, CLSCTX_ALL,
                                   __uuidof(ISpRecognizer), reinterpret_cast<void**>(rec.Put()))) &&
        SUCCEEDED(rec->SetRecognizer(token.Get())) &&
        SUCCEEDED(CoCreateInstance(kClsidSpAudioInSiri, nullptr, CLSCTX_ALL,
                                   IID_IUnknown, reinterpret_cast<void**>(audio.Put()))) &&
        SUCCEEDED(rec->SetInput(audio.Get(), TRUE)) &&
        SUCCEEDED(rec->CreateRecoContext(ctx.Put())) &&
        SUCCEEDED(ctx->SetNotifyWin32Event()) &&
        SUCCEEDED(ctx->SetInterest(kMask, kMask)) &&
        SUCCEEDED(ctx->CreateGrammar(1, gram.Put())) &&
        SUCCEEDED(gram->LoadDictation(nullptr, SPLO_STATIC)) &&
        SUCCEEDED(gram->SetDictationState(SPRS_ACTIVE));
    if (sapiOk && rec) {
        rec->SetPropertyNum(L"AdaptationOn", 0);
        rec->SetPropertyNum(L"HighConfidenceThreshold", 70);
    }

    std::wstring heard, partial;
    ULONGLONG tStart = GetTickCount64();
    ULONGLONG lastActivityMs = tStart;
    float autoGainRef = 0.08f; // Adapts dynamically to quiet or loud microphones!

    while (!g_unloading && !g_recCancelReq.load() && !g_recStopReq.load()) {
        ULONGLONG now = GetTickCount64();
        if (now - tStart > 14000) break;
        if (!heard.empty() && (now - lastActivityMs > 1150)) break;

        if (waveMeterOk) {
            for (int i = 0; i < kMeterBufs; ++i) {
                if (mHdrs[i].dwFlags & 0x01) {
                    size_t nS = mHdrs[i].dwBytesRecorded / sizeof(int16_t);
                    double sumSq = 0.0;
                    for (size_t s = 0; s < nS; ++s) {
                        double v = mBufs[i][s] / 32768.0;
                        sumSq += v * v;
                    }
                    float rms = nS ? (float)std::sqrt(sumSq / nS) : 0.0f;
                    // Noise gate below ambient floor (~0.008) + smooth adaptive auto-gain
                    float gated = std::max(0.0f, rms - 0.008f);
                    if (gated > autoGainRef) autoGainRef = autoGainRef * 0.65f + gated * 0.35f;
                    else autoGainRef = std::max(0.055f, autoGainRef * 0.992f);
                    float norm = std::clamp(std::sqrt(gated / std::max(0.045f, autoGainRef)), 0.0f, 1.0f);
                    g_audioLevel.store(norm, std::memory_order_relaxed);
                    if (norm > 0.22f) lastActivityMs = now;
                    mHdrs[i].dwFlags &= ~0x01u;
                    mm.Add(hWave, &mHdrs[i], sizeof(WaveHdrSiri));
                }
            }
        } else if (meter) {
            float pk = 0.0f;
            if (SUCCEEDED(meter->GetPeakValue(&pk))) {
                float gated = std::max(0.0f, pk - 0.01f);
                float norm = std::clamp(std::sqrt(gated) * 1.85f, 0.0f, 1.0f);
                g_audioLevel.store(norm, std::memory_order_relaxed);
                if (norm > 0.22f) lastActivityMs = now;
            }
        }
        if (sapiOk) {
            SPEVENT ev{};
            ULONG got = 0;
            while (ctx->GetEvents(1, &ev, &got) == S_OK && got) {
                if ((ev.eEventId == SPEI_RECOGNITION || ev.eEventId == SPEI_HYPOTHESIS) &&
                    ev.elParamType == SPET_LPARAM_IS_OBJECT && ev.lParam) {
                    auto* r = reinterpret_cast<ISpRecoResult*>(ev.lParam);
                    LPWSTR txt = nullptr;
                    if (SUCCEEDED(r->GetText(SP_GETWHOLEPHRASE, SP_GETWHOLEPHRASE, TRUE, &txt, nullptr)) && txt) {
                        std::wstring seg = txt;
                        while (!seg.empty() && iswspace(seg.front())) seg.erase(seg.begin());
                        while (!seg.empty() && iswspace(seg.back())) seg.pop_back();
                        if (!seg.empty()) {
                            g_heardSpeech = true;
                            lastActivityMs = now;
                            if (ev.eEventId == SPEI_RECOGNITION) {
                                if (!heard.empty()) heard += L" ";
                                heard += seg;
                                partial.clear();
                                if (onPartial) onPartial(heard);
                            } else {
                                partial = seg;
                                std::wstring live = heard.empty() ? partial : (heard + L" " + partial);
                                if (onPartial) onPartial(live);
                            }
                        }
                        CoTaskMemFree(txt);
                    }
                }
                if (ev.elParamType == SPET_LPARAM_IS_OBJECT && ev.lParam)
                    reinterpret_cast<IUnknown*>(ev.lParam)->Release();
                else if ((ev.elParamType == SPET_LPARAM_IS_POINTER || ev.elParamType == SPET_LPARAM_IS_STRING) && ev.lParam)
                    CoTaskMemFree((void*)ev.lParam);
            }
        }
        Sleep(16);
    }

    if (!partial.empty()) {
        if (!heard.empty()) heard += L" ";
        heard += partial;
    }
    if (sapiOk) {
        gram->SetDictationState(SPRS_INACTIVE);
        rec->SetRecoState(SPRST_INACTIVE);
    }
    if (waveMeterOk && hWave) {
        mm.Stop(hWave);
        mm.Reset(hWave);
        for (int i = 0; i < kMeterBufs; ++i) mm.Unprep(hWave, &mHdrs[i], sizeof(WaveHdrSiri));
        mm.Close(hWave);
    }
    g_audioLevel = 0.0f;
    if (SUCCEEDED(hrCo)) CoUninitialize();

    if (g_recCancelReq.load()) {
        outErr = L"Voice capture cancelled";
        return false;
    }
    if (!sapiOk && heard.empty()) {
        outErr = L"Windows Speech Recognizer unavailable — add a free Groq key for Whisper voice";
        return false;
    }
    while (!heard.empty() && iswspace(heard.front())) heard.erase(heard.begin());
    while (!heard.empty() && iswspace(heard.back())) heard.pop_back();
    if (heard.empty()) {
        outErr = L"No speech detected";
        return false;
    }
    outText = std::move(heard);
    return true;
}

// ---- Apple Intelligence Conic Gradient Sampler, Volumetric Siri Plasma Ribbon & Voice Sphere Orb ----
Gdiplus::Color SampleAppleIntelConic(float angleRad, BYTE alpha) {
    static constexpr float kRgb[5][3] = {
        {141.0f, 159.0f, 255.0f},  // #8D9FFF Periwinkle Blue
        {188.0f, 130.0f, 243.0f},  // #BC82F3 Orchid Violet
        {245.0f, 185.0f, 234.0f},  // #F5B9EA Luminous Pink
        {255.0f, 103.0f, 120.0f},  // #FF6778 Coral Rose
        {255.0f, 186.0f, 113.0f},  // #FFBA71 Warm Peach
    };
    constexpr float kTwoPi = 6.2831853f;
    float u = std::fmod(angleRad, kTwoPi);
    if (u < 0.0f) u += kTwoPi;
    float f = (u / kTwoPi) * 5.0f;
    int i0 = ((int)std::floor(f)) % 5;
    int i1 = (i0 + 1) % 5;
    float t = f - std::floor(f);
    float s = t * t * (3.0f - 2.0f * t);
    BYTE r = (BYTE)std::clamp((int)std::lround(kRgb[i0][0] * (1.0f - s) + kRgb[i1][0] * s), 0, 255);
    BYTE g = (BYTE)std::clamp((int)std::lround(kRgb[i0][1] * (1.0f - s) + kRgb[i1][1] * s), 0, 255);
    BYTE b = (BYTE)std::clamp((int)std::lround(kRgb[i0][2] * (1.0f - s) + kRgb[i1][2] * s), 0, 255);
    return Gdiplus::Color(alpha, r, g, b);
}

inline float OrbSmoothStep(float x) {
    x = std::clamp(x, 0.0f, 1.0f);
    return x * x * (3.0f - 2.0f * x);
}

// Exact volumetric macOS 27 Siri Plasma-Aurora Ribbon (shared by Stage 1 Bar Wave & Voice Sphere Orb)
void DrawPlasmaRibbon(Gdiplus::Graphics& g, float cx, float cy, float halfW, float R,
                      float t, float energy, float alpha, float dpiScale) {
    namespace gp = Gdiplus;
    if (R < 3.0f || halfW < 3.0f || alpha <= 0.002f) return;
    constexpr float kPiS = 3.14159265f;
    float en = std::clamp(energy, 0.0f, 1.25f);
    float pulse = 0.72f + 0.28f * (0.52f * std::sin(t * 4.6f) + 0.32f * std::sin(t * 8.4f + 1.1f) + 0.16f * std::cos(t * 12.2f));
    float amp = R * (0.045f + 0.31f * en) * pulse;
    float eqY = cy + R * 0.04f;
    float x0 = cx - halfW, x1 = cx + halfW;
    constexpr int kSteps = 56;
    gp::PointF poly[(kSteps + 1) * 2];
    gp::PointF midPts[kSteps + 1];

    for (int i = 0; i <= kSteps; ++i) {
        float u = (float)i / kSteps;
        float x = x0 + (x1 - x0) * u;
        float sinU = std::max(0.0f, std::sin(u * kPiS));
        float env = std::pow(sinU, 1.45f);
        float wv = (std::sin(u * kPiS * 2.2f - t * 3.8f)
                  + (0.40f + 0.30f * en) * std::sin(u * kPiS * 3.9f + t * 3.1f)
                  + (0.20f + 0.26f * en) * std::cos(u * kPiS * 5.6f - t * 5.8f)) * amp * env;
        float thick = R * (0.11f + 0.18f * en) * env;
        poly[i] = {x, eqY + wv * 0.85f - thick * (0.78f + 0.22f * std::sin(u * kPiS * 2.0f - t * 2.8f))};
        midPts[i] = {x, eqY + wv};
        poly[(kSteps + 1) * 2 - 1 - i] = {x, eqY + wv * 1.05f + thick * (0.92f + 0.25f * std::cos(u * kPiS * 2.4f + t * 3.1f))};
    }

    auto fillEllipGlow = [&](float gx, float gy, float rx, float ry, BYTE A, BYTE cR, BYTE cG, BYTE cB) {
        if (A == 0 || rx < 2.0f || ry < 2.0f) return;
        gp::GraphicsPath ep;
        ep.AddEllipse(gx - rx, gy - ry, rx * 2.0f, ry * 2.0f);
        gp::PathGradientBrush pgb(&ep);
        gp::Color cOut(0, cR, cG, cB);
        INT cnt = 1;
        pgb.SetCenterColor(gp::Color(A, cR, cG, cB));
        pgb.SetSurroundColors(&cOut, &cnt);
        gp::Color cols[3] = {gp::Color(0, cR, cG, cB), gp::Color((BYTE)(A * 0.36f), cR, cG, cB), gp::Color(A, cR, cG, cB)};
        gp::REAL pos[3] = {0.0f, 0.48f, 1.0f};
        pgb.SetInterpolationColors(cols, pos, 3);
        g.FillPath(&pgb, &ep);
    };

    // 1. Ambient cyan bloom above + warm orange-crimson bounce below
    fillEllipGlow(cx, eqY - R * 0.16f, halfW * 0.85f, R * 0.65f,
                  (BYTE)std::clamp((int)std::lround((0.34f + 0.20f * en) * alpha * 255.0f), 0, 255), 56, 212, 255);
    fillEllipGlow(cx, eqY + R * 0.24f, halfW * 0.88f, R * 0.72f,
                  (BYTE)std::clamp((int)std::lround((0.36f + 0.18f * en) * alpha * 255.0f), 0, 255), 255, 110, 48);

    // 2. Volumetric plasma body fill + velvety outer halo stroke
    float gTop = eqY - R * 0.28f;
    float gBot = eqY + R * 0.30f;
    if (gBot - gTop < 2.0f) gBot = gTop + 2.0f;
    auto bA = [&](float f) { return (BYTE)std::clamp((int)std::lround(f * alpha * 255.0f), 0, 255); };
    gp::LinearGradientBrush bodyBr(gp::PointF(cx, gTop), gp::PointF(cx, gBot),
                                   gp::Color(0, 56, 212, 255), gp::Color(0, 242, 54, 54));
    gp::Color rCols[8] = {
        gp::Color(0, 56, 212, 255),
        gp::Color(bA(0.88f), 56, 212, 255),
        gp::Color(bA(0.94f), 76, 166, 255),
        gp::Color(bA(0.98f), 255, 255, 255),
        gp::Color(bA(0.95f), 255, 228, 122),
        gp::Color(bA(0.92f), 255, 122, 40),
        gp::Color(bA(0.82f), 242, 54, 54),
        gp::Color(0, 242, 54, 54)
    };
    gp::REAL rPos[8] = {0.0f, 0.18f, 0.36f, 0.50f, 0.62f, 0.78f, 0.92f, 1.0f};
    bodyBr.SetInterpolationColors(rCols, rPos, 8);
    bodyBr.SetWrapMode(gp::WrapModeTileFlipXY);
    gp::GraphicsPath bodyPath;
    bodyPath.AddPolygon(poly, (kSteps + 1) * 2);
    g.FillPath(&bodyBr, &bodyPath);

    gp::LinearGradientBrush haloBr(gp::PointF(cx, gTop), gp::PointF(cx, gBot),
                                   gp::Color(bA(0.20f), 56, 212, 255), gp::Color(bA(0.14f), 242, 54, 54));
    gp::Color hCols[4] = {
        gp::Color(bA(0.20f), 56, 212, 255),
        gp::Color(bA(0.24f), 255, 255, 255),
        gp::Color(bA(0.22f), 255, 128, 52),
        gp::Color(bA(0.14f), 242, 54, 54)
    };
    gp::REAL hPos[4] = {0.0f, 0.48f, 0.78f, 1.0f};
    haloBr.SetInterpolationColors(hCols, hPos, 4);
    haloBr.SetWrapMode(gp::WrapModeTileFlipXY);
    gp::Pen haloPen(&haloBr, std::max(1.8f * dpiScale, R * 0.072f));
    haloPen.SetLineJoin(gp::LineJoinRound);
    g.DrawPath(&haloPen, &bodyPath);

    // 3. White-gold luminous center crest spine
    gp::LinearGradientBrush crestBr(gp::PointF(x0, eqY), gp::PointF(x1, eqY),
                                    gp::Color(0, 255, 255, 255), gp::Color(0, 255, 255, 255));
    gp::Color cCols[5] = {
        gp::Color(0, 255, 255, 255),
        gp::Color(bA(0.86f), 255, 245, 198),
        gp::Color(bA(0.98f), 255, 255, 255),
        gp::Color(bA(0.86f), 255, 228, 122),
        gp::Color(0, 255, 255, 255)
    };
    gp::REAL cPos[5] = {0.0f, 0.20f, 0.50f, 0.80f, 1.0f};
    crestBr.SetInterpolationColors(cCols, cPos, 5);
    gp::Pen crestWide(&crestBr, std::max(2.2f * dpiScale, R * 0.095f));
    crestWide.SetStartCap(gp::LineCapRound); crestWide.SetEndCap(gp::LineCapRound); crestWide.SetLineJoin(gp::LineJoinRound);
    g.DrawLines(&crestWide, midPts, kSteps + 1);
    gp::Pen crestCore(&crestBr, std::max(1.2f * dpiScale, R * 0.045f));
    crestCore.SetStartCap(gp::LineCapRound); crestCore.SetEndCap(gp::LineCapRound); crestCore.SetLineJoin(gp::LineJoinRound);
    g.DrawLines(&crestCore, midPts, kSteps + 1);
}

// Volumetric Obsidian-Glass Siri Voice Sphere Orb (supports both 96x96 spheres & morphing capsules + live desktop lens refraction!)
void DrawVoiceSphereOrb(Gdiplus::Graphics& g, float x, float y, float w, float h,
                        float t, float energy, bool isLoading, float dpiScale,
                        BYTE const* rawBg = nullptr, int rawW = 0, int rawH = 0,
                        int bgOffX = 0, int bgOffY = 0,
                        BYTE const* blurBg = nullptr, int blurW = 0, int blurH = 0,
                        int blurSrcW = 0, int blurSrcH = 0,
                        bool dark = true, bool solidMode = false,
                        float loadFade = -1.0f, bool fastMotion = false,
                        float wobbleAmp = 0.0f) {
    namespace gp = Gdiplus;
    float R = std::min(w, h) * 0.5f;
    if (R < 3.0f) return;
    float cx = x + w * 0.5f;
    float cy = y + h * 0.5f;
    float capRad = R;
    float roundness = std::clamp(1.0f - (w - h) / std::max(1.0f, h * 1.4f), 0.0f, 1.0f);

    // 1. Smooth band-free radial drop shadow under orb (bounded safely inside shadowPad!)
    if (R >= 12.0f) {
        float shRx = w * 0.62f, shRy = h * 0.62f;
        float shCy = cy + R * 0.18f;
        gp::GraphicsPath shP;
        shP.AddEllipse(cx - shRx, shCy - shRy, shRx * 2.0f, shRy * 2.0f);
        gp::PathGradientBrush shBr(&shP);
        gp::Color sOut(0, 0, 0, 0);
        INT cnt = 1;
        BYTE sMax = dark ? 124 : 58;
        BYTE sMid = dark ? 56 : 26;
        BYTE sLow = dark ? 14 : 7;
        shBr.SetCenterColor(gp::Color(sMax, 0, 0, 0));
        shBr.SetSurroundColors(&sOut, &cnt);
        gp::Color sCols[4] = {gp::Color(0, 0, 0, 0), gp::Color(sLow, 0, 0, 0), gp::Color(sMid, 0, 0, 0), gp::Color(sMax, 0, 0, 0)};
        gp::REAL sPos[4] = {0.0f, 0.25f, 0.56f, 1.0f};
        shBr.SetInterpolationColors(sCols, sPos, 4);
        g.FillPath(&shBr, &shP);
    }

    // 2x supersampling when settled & round (generous padding so 1.30x zoom + 16% liquid wobble NEVER clips!)
    float wAmp = (!isLoading && roundness > 0.82f) ? std::clamp(wobbleAmp, 0.0f, 1.35f) : 0.0f;
    int ss = (!fastMotion && roundness > 0.82f && w <= 220.0f && h <= 220.0f) ? 2 : 1;
    float sw = w * (float)ss;
    float sh = h * (float)ss;
    float pad = (ss == 2) ? ((wAmp > 0.004f) ? (std::ceil(std::max(sw, sh) * 0.14f) + 8.0f) : 3.0f) : 0.0f;
    float sR = R * (float)ss;
    float sDpi = dpiScale * (float)ss;
    int bW = std::clamp((int)std::ceil(sw + pad * 2.0f) + 4, 8, 1200);
    int bH = std::clamp((int)std::ceil(sh + pad * 2.0f) + 4, 8, 680);
    std::vector<BYTE> orbPx((size_t)bW * bH * 4, 0);
    {
        gp::Bitmap orbBmp(bW, bH, bW * 4, PixelFormat32bppPARGB, orbPx.data());
        gp::Graphics og(&orbBmp);
        og.SetSmoothingMode(gp::SmoothingModeAntiAlias);
        og.SetInterpolationMode(fastMotion ? gp::InterpolationModeBilinear : gp::InterpolationModeHighQualityBicubic);
        og.SetPixelOffsetMode(gp::PixelOffsetModeHalf);

        float lcx = pad + sw * 0.5f;
        float lcy = pad + sh * 0.5f;

        // 2. Smooth frosted spherical lens refraction (always uses blurred backdrop so background window letters NEVER show inside the orb!)
        (void)rawBg; (void)rawW; (void)rawH;
        bool drewBg = false;
        if (!solidMode) {
            if (roundness > 0.86f && blurBg && blurW > 2 && blurH > 2 && blurSrcW > 2 && blurSrcH > 2 && R >= 14.0f) {
                // Smoothly blend lens magnification to 1.0 as roundness -> 0.86 so sphere<->capsule morph has ZERO frame-4 snap!
                float lensK = std::clamp((roundness - 0.86f) / 0.14f, 0.0f, 1.0f);
                int orbSz = fastMotion
                    ? std::clamp((int)std::ceil(R * 0.72f) + 2, 16, 48)
                    : std::clamp((int)std::ceil(R * 1.05f) + 2, 16, 96);
                std::vector<BYTE> refr((size_t)orbSz * orbSz * 4, 0);
                float half = orbSz * 0.5f;
                float sxScale = (float)blurW / (float)blurSrcW;
                float syScale = (float)blurH / (float)blurSrcH;
                float bCx = (cx - (float)bgOffX) * sxScale;
                float bCy = (cy - (float)bgOffY) * syScale;
                float radBx = R * sxScale;
                float radBy = R * syScale;
                for (int py = 0; py < orbSz; ++py) {
                    float dy = (py + 0.5f - half) / half;
                    for (int px = 0; px < orbSz; ++px) {
                        float dx = (px + 0.5f - half) / half;
                        float r2 = std::min(1.0f, dx * dx + dy * dy);
                        float mag = 1.0f + ((0.78f + 0.22f * r2) - 1.0f) * lensK;
                        float sx = std::clamp(bCx + dx * radBx * mag, 0.0f, (float)(blurW - 1));
                        float sy = std::clamp(bCy + dy * radBy * mag + 0.14f * radBy * r2 * lensK, 0.0f, (float)(blurH - 1));
                        int x0 = (int)sx, y0 = (int)sy;
                        int x1 = std::min(blurW - 1, x0 + 1), y1 = std::min(blurH - 1, y0 + 1);
                        float fx = sx - x0, fy = sy - y0;
                        float w00 = (1.0f - fx) * (1.0f - fy);
                        float w10 = fx * (1.0f - fy);
                        float w01 = (1.0f - fx) * fy;
                        float w11 = fx * fy;
                        BYTE const* p00 = blurBg + ((size_t)y0 * blurW + x0) * 4;
                        BYTE const* p10 = blurBg + ((size_t)y0 * blurW + x1) * 4;
                        BYTE const* p01 = blurBg + ((size_t)y1 * blurW + x0) * 4;
                        BYTE const* p11 = blurBg + ((size_t)y1 * blurW + x1) * 4;
                        BYTE* dp = refr.data() + ((size_t)py * orbSz + px) * 4;
                        dp[0] = (BYTE)(p00[0]*w00 + p10[0]*w10 + p01[0]*w01 + p11[0]*w11);
                        dp[1] = (BYTE)(p00[1]*w00 + p10[1]*w10 + p01[1]*w01 + p11[1]*w11);
                        dp[2] = (BYTE)(p00[2]*w00 + p10[2]*w10 + p01[2]*w01 + p11[2]*w11);
                        dp[3] = 255;
                    }
                }
                gp::Bitmap refBmp(orbSz, orbSz, orbSz * 4, PixelFormat32bppPARGB, refr.data());
                // Fill the full supersampled buffer (including wobble margin) so wobbling crests NEVER sample empty transparent pixels!
                og.DrawImage(&refBmp, gp::RectF(0.0f, 0.0f, (float)bW, (float)bH));
                drewBg = true;
            } else if (blurBg && blurW > 2 && blurH > 2 && blurSrcW > 2 && blurSrcH > 2) {
                gp::Bitmap bBmp(blurW, blurH, blurW * 4, PixelFormat32bppPARGB, const_cast<BYTE*>(blurBg));
                og.DrawImage(&bBmp, gp::RectF(pad + ((float)bgOffX - x) * ss, pad + ((float)bgOffY - y) * ss,
                                               (float)blurSrcW * ss, (float)blurSrcH * ss));
                drewBg = true;
            }
        }
        if (solidMode) {
            // Solid Dark / Solid Light: crisp opaque studio satin sphere covering full wobble buffer!
            gp::LinearGradientBrush sb(gp::PointF(lcx, 0.0f), gp::PointF(lcx, (float)bH),
                                       dark ? gp::Color(255, 8, 9, 14) : gp::Color(255, 255, 255, 255),
                                       dark ? gp::Color(255, 30, 34, 46) : gp::Color(255, 224, 230, 242));
            gp::Color sCols[4] = {
                dark ? gp::Color(255,   8,   9,  14) : gp::Color(255, 255, 255, 255),
                dark ? gp::Color(255,  14,  16,  23) : gp::Color(255, 247, 249, 254),
                dark ? gp::Color(255,  22,  25,  35) : gp::Color(255, 236, 240, 249),
                dark ? gp::Color(255,  30,  34,  46) : gp::Color(255, 224, 230, 242)
            };
            gp::REAL sPos[4] = {0.0f, 0.36f, 0.72f, 1.0f};
            sb.SetInterpolationColors(sCols, sPos, 4);
            sb.SetWrapMode(gp::WrapModeTileFlipXY);
            og.FillRectangle(&sb, 0.0f, 0.0f, (float)bW, (float)bH);
        } else if (!drewBg) {
            gp::LinearGradientBrush fb(gp::PointF(lcx, 0.0f), gp::PointF(lcx, (float)bH),
                                       dark ? gp::Color(255, 8, 10, 16) : gp::Color(255, 250, 252, 255),
                                       dark ? gp::Color(255, 76, 128, 186) : gp::Color(255, 214, 228, 248));
            og.FillRectangle(&fb, 0.0f, 0.0f, (float)bW, (float)bH);
        }

        // 3. Upper glass dome (customizable or synced with Spotlight Top Shade) + lower glass hemisphere tint!
        if (!solidMode) {
            bool orbHasTint = false;
            uint8_t oTint[3]{};
            int oTintStr = 35;
            if (g_settings.siriOrbTintMode == 1) {
                orbHasTint = true;
                oTint[0] = g_settings.siriOrbTintColor[0]; oTint[1] = g_settings.siriOrbTintColor[1]; oTint[2] = g_settings.siriOrbTintColor[2];
                oTintStr = std::clamp(g_settings.spotlightBlurTintStrength, 10, 100);
            } else if (g_settings.siriOrbTintMode == 0) {
                orbHasTint = ResolveSpotlightBlurTint(oTint, oTintStr);
            }
            if (orbHasTint) {
                BYTE ta = (BYTE)std::clamp((int)std::lround((dark ? 112.0f : 94.0f) * (oTintStr / 100.0f)), 10, 150);
                gp::SolidBrush tb(gp::Color(ta, oTint[0], oTint[1], oTint[2]));
                og.FillRectangle(&tb, 0.0f, 0.0f, (float)bW, (float)bH);
            }

            bool orbCapOff = (g_settings.siriOrbTopCapMode == 2) ||
                             (g_settings.siriOrbTopCapMode == 0 && g_settings.spotlightTopCapMode == 2);
            if (!orbCapOff) {
                bool customDome = (g_settings.siriOrbTopCapMode == 1) ||
                                  (g_settings.siriOrbTopCapMode == 0 && g_settings.spotlightTopCapMode == 1);
                int cR = dark ? 2 : 255, cG = dark ? 3 : 255, cB = dark ? 5 : 255;
                if (g_settings.siriOrbTopCapMode == 1) {
                    cR = g_settings.siriOrbTopCapColor[0]; cG = g_settings.siriOrbTopCapColor[1]; cB = g_settings.siriOrbTopCapColor[2];
                } else if (g_settings.siriOrbTopCapMode == 0 && g_settings.spotlightTopCapMode == 1) {
                    cR = g_settings.spotlightTopCapColor[0]; cG = g_settings.spotlightTopCapColor[1]; cB = g_settings.spotlightTopCapColor[2];
                }
                float capScale = std::clamp(g_settings.spotlightTopCapOpacity / 86.0f, 0.0f, 1.16f);
                auto scA = [capScale](int a) { return (BYTE)std::clamp((int)std::lround(a * capScale), 0, 250); };
                if (customDome) {
                    gp::Color dCols[6] = {
                        gp::Color(scA(242), (BYTE)cR, (BYTE)cG, (BYTE)cB),
                        gp::Color(scA(226), (BYTE)cR, (BYTE)cG, (BYTE)cB),
                        gp::Color(scA(140), (BYTE)cR, (BYTE)cG, (BYTE)cB),
                        gp::Color(scA( 54), (BYTE)cR, (BYTE)cG, (BYTE)cB),
                        gp::Color(scA( 22), (BYTE)cR, (BYTE)cG, (BYTE)cB),
                        gp::Color( 14, 255, 255, 255)
                    };
                    gp::REAL dPos[6] = {0.0f, 0.34f, 0.50f, 0.66f, 0.85f, 1.0f};
                    gp::LinearGradientBrush dome(gp::PointF(lcx, 0.0f), gp::PointF(lcx, (float)bH), dCols[0], dCols[5]);
                    dome.SetInterpolationColors(dCols, dPos, 6);
                    dome.SetWrapMode(gp::WrapModeTileFlipXY);
                    og.FillRectangle(&dome, 0.0f, 0.0f, (float)bW, (float)bH);
                } else if (dark) {
                    gp::Color dCols[6] = {
                        gp::Color(scA(242),  2,  3,  5),
                        gp::Color(scA(230),  4,  5,  8),
                        gp::Color(scA(144),  8, 10, 14),
                        gp::Color(scA( 56), 14, 15, 20),
                        gp::Color(scA( 23), 22, 24, 30),
                        gp::Color( 14, 255, 255, 255)
                    };
                    gp::REAL dPos[6] = {0.0f, 0.34f, 0.50f, 0.66f, 0.85f, 1.0f};
                    gp::LinearGradientBrush dome(gp::PointF(lcx, 0.0f), gp::PointF(lcx, (float)bH), dCols[0], dCols[5]);
                    dome.SetInterpolationColors(dCols, dPos, 6);
                    dome.SetWrapMode(gp::WrapModeTileFlipXY);
                    og.FillRectangle(&dome, 0.0f, 0.0f, (float)bW, (float)bH);
                } else {
                    gp::Color dCols[6] = {
                        gp::Color(scA(238), 255, 255, 255),
                        gp::Color(scA(222), 252, 253, 255),
                        gp::Color(scA(142), 248, 250, 255),
                        gp::Color(scA( 62), 244, 247, 255),
                        gp::Color(scA( 28), 242, 246, 255),
                        gp::Color( 18, 255, 255, 255)
                    };
                    gp::REAL dPos[6] = {0.0f, 0.34f, 0.50f, 0.66f, 0.85f, 1.0f};
                    gp::LinearGradientBrush dome(gp::PointF(lcx, 0.0f), gp::PointF(lcx, (float)bH), dCols[0], dCols[5]);
                    dome.SetInterpolationColors(dCols, dPos, 6);
                    dome.SetWrapMode(gp::WrapModeTileFlipXY);
                    og.FillRectangle(&dome, 0.0f, 0.0f, (float)bW, (float)bH);
                }
            }
        }

        // 4. Clean uninterrupted lower glass hemisphere (no curved arc lines below the plasma wave)

        // 5. Volumetric plasma-aurora ribbon with smooth continuous cross-fade to/from loading dots
        float lf = (loadFade >= 0.0f) ? std::clamp(loadFade, 0.0f, 1.0f) : (isLoading ? 1.0f : 0.0f);
        float ribEn = energy * (1.0f - lf) + 0.22f * lf;
        float ribAl = 1.0f * (1.0f - lf) + 0.24f * lf;
        DrawPlasmaRibbon(og, lcx, lcy, (sw * 0.5f) * 0.94f, sR, t, ribEn, ribAl, sDpi);
        if (lf > 0.01f) {
            BYTE vA = (BYTE)std::clamp((int)std::lround((dark ? 122.0f : 135.0f) * lf), 0, 255);
            gp::SolidBrush veil(dark ? gp::Color(vA, 3, 4, 7) : gp::Color(vA, 248, 250, 255));
            og.FillRectangle(&veil, 0.0f, 0.0f, (float)bW, (float)bH);
        }

        // 6. Wobble-synchronized 9-stop cyan/white/amber bottom caustic arc helper (hugs deformed liquid rim!)
        auto evalOrbDeform = [&](float ang) -> float {
            if (wAmp <= 0.004f) return 1.0f;
            return 1.0f
                 + 0.078f * wAmp * std::sin(2.0f * ang - t * 6.8f)
                 + 0.052f * wAmp * std::cos(3.0f * ang + t * 5.1f)
                 + 0.030f * wAmp * std::sin(4.0f * ang - t * 8.4f);
        };
        auto drawSyncedBottomCaustic = [&](gp::Graphics& dstG, float rxBase, float ryBase) {
            if (solidMode || roundness <= 0.25f) return;
            float ca = OrbSmoothStep((roundness - 0.25f) / 0.75f);
            auto drawWobbleArc = [&](float radOff, float startDeg, float sweepDeg, float swLine, float op) {
                float rrx = rxBase - radOff, rry = ryBase - radOff;
                if (rrx <= 2.0f || rry <= 2.0f) return;
                auto aB = [&](float f) { return (BYTE)std::clamp((int)std::lround(f * op * ca * 255.0f), 0, 255); };
                gp::LinearGradientBrush br(gp::PointF(lcx - rrx * 1.12f, lcy), gp::PointF(lcx + rrx * 1.12f, lcy),
                                           gp::Color(0, 72, 196, 255), gp::Color(0, 255, 130, 72));
                gp::Color cols[9] = {
                    gp::Color(0,          72, 196, 255),
                    gp::Color(aB(0.28f),  72, 196, 255),
                    gp::Color(aB(0.62f), 115, 214, 255),
                    gp::Color(aB(0.86f), 230, 242, 255),
                    gp::Color(aB(0.96f), 255, 255, 255),
                    gp::Color(aB(0.86f), 255, 232, 194),
                    gp::Color(aB(0.60f), 255, 173, 107),
                    gp::Color(aB(0.26f), 255, 130,  72),
                    gp::Color(0,         255, 130,  72)
                };
                gp::REAL pos[9] = {0.0f, 0.08f, 0.18f, 0.34f, 0.50f, 0.66f, 0.82f, 0.92f, 1.0f};
                br.SetInterpolationColors(cols, pos, 9);
                gp::Pen pen(&br, swLine);
                pen.SetStartCap(gp::LineCapRound);
                pen.SetEndCap(gp::LineCapRound);
                if (wAmp > 0.004f) {
                    constexpr int kArcPts = 28;
                    gp::PointF pts[kArcPts];
                    for (int ai = 0; ai < kArcPts; ++ai) {
                        float deg = startDeg + sweepDeg * ((float)ai / (float)(kArcPts - 1));
                        float ang = deg * 0.0174532925f;
                        float df = evalOrbDeform(ang);
                        pts[ai] = {lcx + std::cos(ang) * rrx * df, lcy + std::sin(ang) * rry * df};
                    }
                    dstG.DrawCurve(&pen, pts, kArcPts, 0.5f);
                } else {
                    dstG.DrawArc(&pen, lcx - rrx, lcy - rry, rrx * 2.0f, rry * 2.0f, startDeg, sweepDeg);
                }
            };
            float rimScale = std::min(1.0f, R / 36.0f);
            drawWobbleArc(1.6f * sDpi * rimScale, 14.4f, 151.2f, std::max(1.8f * ss, 5.2f * sDpi * rimScale), 0.24f);
            drawWobbleArc(1.3f * sDpi * rimScale, 14.4f, 151.2f, std::max(1.1f * ss, 2.2f * sDpi * rimScale), 0.92f);
            drawWobbleArc(3.6f * sDpi * rimScale, 39.6f, 100.8f, std::max(0.8f * ss, 1.1f * sDpi * rimScale), 0.42f);
        };
        if (ss != 2) {
            drawSyncedBottomCaustic(og, sw * 0.5f, sh * 0.5f);
        }

        // 7. Rotating 8-dot loading circle (fades smoothly with loadFade instead of snapping!)
        if (lf > 0.01f) {
            float spin = t * 6.8f;
            float orbit = sR * 0.30f;
            for (int i = 0; i < 8; ++i) {
                float ang = spin - i * 0.66f;
                float k = 1.0f - i / 8.0f;
                float px = lcx + std::cos(ang) * orbit;
                float py = lcy + std::sin(ang) * orbit;
                float dr = std::max(1.2f * ss, (1.6f + 2.4f * k) * sDpi * std::min(1.0f, R / 42.0f));
                BYTE dA = (BYTE)std::clamp((int)std::lround((0.22f + 0.78f * k) * lf * 255.0f), 0, 255);
                gp::SolidBrush db(dark ? gp::Color(dA, 255, 255, 255) : gp::Color(dA, 24, 28, 38));
                og.FillEllipse(&db, px - dr, py - dr, dr * 2.0f, dr * 2.0f);
            }
        }

        auto makeOrbRimCols = [&](gp::Color outCols[4]) {
            if (solidMode) {
                if (dark) {
                    outCols[0] = gp::Color(62, 255, 255, 255);
                    outCols[1] = gp::Color(44, 255, 255, 255);
                    outCols[2] = gp::Color(52, 255, 255, 255);
                    outCols[3] = gp::Color(72, 255, 255, 255);
                } else {
                    outCols[0] = gp::Color(58, 24, 28, 40);
                    outCols[1] = gp::Color(48, 24, 28, 40);
                    outCols[2] = gp::Color(56, 24, 28, 40);
                    outCols[3] = gp::Color(72, 24, 28, 40);
                }
            } else if (dark) {
                outCols[0] = gp::Color(42,  255, 255, 255);
                outCols[1] = gp::Color(32,  255, 255, 255);
                outCols[2] = gp::Color(124, 199, 224, 255);
                outCols[3] = gp::Color(186, 255, 235, 204);
            } else {
                outCols[0] = gp::Color(58,   22,  26,  38);
                outCols[1] = gp::Color(44,   22,  26,  38);
                outCols[2] = gp::Color(102,  92, 138, 196);
                outCols[3] = gp::Color(128, 204, 146, 108);
            }
        };

        if (ss == 2) {
            // Render supersampled masked orb + organic liquid jelly wobble contour & rim!
            std::vector<BYTE> maskedPx((size_t)bW * bH * 4, 0);
            gp::Bitmap maskedBmp(bW, bH, bW * 4, PixelFormat32bppPARGB, maskedPx.data());
            gp::Graphics mg(&maskedBmp);
            mg.SetSmoothingMode(gp::SmoothingModeAntiAlias);
            mg.SetPixelOffsetMode(gp::PixelOffsetModeHalf);
            gp::TextureBrush orbTex(&orbBmp, gp::WrapModeClamp);

            gp::Color rimCols[4];
            makeOrbRimCols(rimCols);
            gp::LinearGradientBrush rimBr(gp::PointF(lcx, pad - 1.0f), gp::PointF(lcx, pad + sh + 1.0f),
                                          rimCols[0], rimCols[3]);
            gp::REAL rimPos[4] = {0.0f, 0.50f, 0.84f, 1.0f};
            rimBr.SetInterpolationColors(rimCols, rimPos, 4);
            rimBr.SetWrapMode(gp::WrapModeTileFlipXY);
            float bw = std::max(1.6f, 1.15f * sDpi);
            float hf = bw * 0.5f;
            gp::Pen rimPen(&rimBr, bw);

            if (wAmp > 0.004f) {
                constexpr int kPts = 48;
                gp::PointF fillPts[kPts], rimPts[kPts];
                float rx = sw * 0.5f, ry = sh * 0.5f;
                float rrx = std::max(2.0f, rx - hf), rry = std::max(2.0f, ry - hf);
                for (int pi = 0; pi < kPts; ++pi) {
                    float ang = (6.2831853f * (float)pi) / (float)kPts;
                    float deform = evalOrbDeform(ang);
                    float cs = std::cos(ang), sn = std::sin(ang);
                    fillPts[pi] = {lcx + cs * rx * deform, lcy + sn * ry * deform};
                    rimPts[pi]  = {lcx + cs * rrx * deform, lcy + sn * rry * deform};
                }
                gp::GraphicsPath fillP, rimP;
                fillP.AddClosedCurve(fillPts, kPts, 0.5f);
                rimP.AddClosedCurve(rimPts, kPts, 0.5f);
                mg.FillPath(&orbTex, &fillP);
                {
                    gp::GraphicsState cSv = mg.Save();
                    mg.SetClip(&fillP);
                    drawSyncedBottomCaustic(mg, rx, ry);
                    mg.Restore(cSv);
                }
                mg.DrawPath(&rimPen, &rimP);
                float outPad = pad / (float)ss;
                gp::InterpolationMode prevIm = g.GetInterpolationMode();
                g.SetInterpolationMode(gp::InterpolationModeHighQualityBicubic);
                g.DrawImage(&maskedBmp,
                            gp::RectF(x - outPad, y - outPad, w + outPad * 2.0f, h + outPad * 2.0f),
                            0.0f, 0.0f, sw + pad * 2.0f, sh + pad * 2.0f, gp::UnitPixel);
                g.SetInterpolationMode(prevIm);
            } else {
                mg.FillEllipse(&orbTex, pad, pad, sw, sh);
                drawSyncedBottomCaustic(mg, sw * 0.5f, sh * 0.5f);
                mg.DrawEllipse(&rimPen, pad + hf, pad + hf, sw - bw, sh - bw);
                gp::InterpolationMode prevIm = g.GetInterpolationMode();
                g.SetInterpolationMode(gp::InterpolationModeHighQualityBicubic);
                g.DrawImage(&maskedBmp, gp::RectF(x, y, w, h), pad - 1.0f, pad - 1.0f, sw + 2.0f, sh + 2.0f, gp::UnitPixel);
                g.SetInterpolationMode(prevIm);
            }
        } else {
            gp::TextureBrush orbTex(&orbBmp, gp::WrapModeClamp);
            orbTex.TranslateTransform(x, y);
            gp::GraphicsPath clipP;
            DockStackPopup::AddRoundPath(clipP, x, y, w, h, capRad);
            g.FillPath(&orbTex, &clipP);

            gp::Color rimCols[4];
            makeOrbRimCols(rimCols);
            gp::LinearGradientBrush rimBr(gp::PointF(cx, y - 1.0f), gp::PointF(cx, y + h + 1.0f),
                                          rimCols[0], rimCols[3]);
            gp::REAL rimPos[4] = {0.0f, 0.50f, 0.84f, 1.0f};
            rimBr.SetInterpolationColors(rimCols, rimPos, 4);
            rimBr.SetWrapMode(gp::WrapModeTileFlipXY);
            float bw = std::max(1.0f, 1.25f * dpiScale);
            float hf = bw * 0.5f;
            gp::Pen rimPen(&rimBr, bw);
            gp::GraphicsPath rp;
            DockStackPopup::AddRoundPath(rp, x + hf, y + hf, w - bw, h - bw, std::max(0.0f, capRad - hf));
            g.DrawPath(&rimPen, &rp);
        }
    }
}

void DrawAppleIntelOrb(Gdiplus::Graphics& g, float cx, float cy, float radius,
                       float phaseRad, float audioLevel, float energy,
                       bool dark = true, bool solidMode = false) {
    float effEnergy = std::max(0.55f * std::clamp(energy, 0.0f, 1.0f), std::clamp(audioLevel, 0.0f, 1.0f));
    float dpiEst = std::clamp(radius / 18.0f, 0.85f, 1.6f);
    DrawVoiceSphereOrb(g, cx - radius, cy - radius, radius * 2.0f, radius * 2.0f,
                       phaseRad * 1.35f, effEnergy, false, dpiEst,
                       nullptr, 0, 0, 0, 0, nullptr, 0, 0, 0, 0, dark, solidMode);
}

// Stage 1 Full-Bar Volumetric Plasma-Aurora Ribbon (identical material to Siri Orb for seamless morph!)
void DrawSiriVoiceWave(Gdiplus::Graphics& g, float x, float y, float w, float h,
                       float phaseRad, float audioLevel, float dpiScale) {
    if (w < 30.0f || h < 8.0f) return;
    float energy = std::max(0.58f, std::clamp(audioLevel, 0.0f, 1.0f));
    DrawPlasmaRibbon(g, x + w * 0.5f, y + h * 0.5f, w * 0.48f, h * 0.52f,
                     phaseRad * 1.45f, energy, 1.0f, dpiScale);
}

// Smooth feathered Apple Intelligence inner glass aura (follows rounded contour cleanly with zero hard top line!)
void DrawAppleIntelCardShimmer(Gdiplus::Graphics& g, Gdiplus::GraphicsPath const& clipPath,
                               float x, float y, float w, float h, float dpiScale,
                               float phaseRad, float intensity) {
    if (intensity <= 0.02f || w < 20.0f || h < 20.0f) return;
    namespace gp = Gdiplus;
    gp::GraphicsState sv = g.Save();
    g.SetClip(&clipPath);

    // Dual softly breathing radial lobes tucked inside the upper glass contour
    for (int lobe = 0; lobe < 2; ++lobe) {
        float ph = phaseRad * (lobe == 0 ? 0.65f : -0.52f) + (lobe == 0 ? 0.0f : 2.35f);
        float shift = 0.5f + (lobe == 0 ? 0.26f : -0.24f) * std::sin(ph);
        float glowW = w * (lobe == 0 ? 0.88f : 0.72f);
        float glowH = std::min(h * 0.58f, (lobe == 0 ? 84.0f : 66.0f) * dpiScale);
        float gx = x + w * shift - glowW * 0.5f;
        float gy = y - glowH * 0.56f;
        gp::GraphicsPath ap;
        ap.AddEllipse(gx, gy, glowW, glowH * 2.0f);
        gp::PathGradientBrush pgb(&ap);
        BYTE midA = (BYTE)std::clamp((int)std::lround((lobe == 0 ? 44.0f : 32.0f) * intensity), 0, 62);
        gp::Color cMid = SampleAppleIntelConic(phaseRad * 0.55f + lobe * 2.1f, midA);
        gp::Color cOut(0, cMid.GetR(), cMid.GetG(), cMid.GetB());
        INT cnt = 1;
        pgb.SetCenterColor(cMid);
        pgb.SetSurroundColors(&cOut, &cnt);
        g.FillPath(&pgb, &ap);
    }

    // Softly feathered iridescent perimeter glow hugging the actual rounded path (no straight clipped streak!)
    gp::LinearGradientBrush rimGrad(
        gp::PointF(x, y), gp::PointF(x + w, y + h * 0.35f),
        SampleAppleIntelConic(phaseRad * 0.75f, (BYTE)std::clamp((int)std::lround(74.0f * intensity), 0, 96)),
        SampleAppleIntelConic(phaseRad * 0.75f + 2.6f, (BYTE)std::clamp((int)std::lround(74.0f * intensity), 0, 96)));
    gp::Pen softRim(&rimGrad, 2.2f * dpiScale);
    softRim.SetLineJoin(gp::LineJoinRound);
    g.DrawPath(&softRim, &clipPath);
    g.Restore(sv);
}

// ---- Offline Windows SAPI Text-to-Speech (COM ISpVoice — zero extra headers/libs) ----
constexpr GUID kCLSID_SpVoiceLocal = {
    0x96749377, 0x3391, 0x11D2, {0x9E, 0xE3, 0x00, 0xC0, 0x4F, 0x79, 0x73, 0x96}};
constexpr GUID kIID_ISpVoiceLocal = {
    0x6C44DF74, 0x72B9, 0x4992, {0xA1, 0xEC, 0xEF, 0x99, 0x6E, 0x04, 0x22, 0xD4}};

struct ISpVoiceMinimal : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE SetNotifySink(IUnknown*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetNotifyWindowMessage(HWND, UINT, WPARAM, LPARAM) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetNotifyCallbackFunction(void*, WPARAM, LPARAM) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetNotifyCallbackInterface(void*, WPARAM, LPARAM) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetNotifyWin32Event() = 0;
    virtual HRESULT STDMETHODCALLTYPE WaitForNotifyEvent(DWORD) = 0;
    virtual HANDLE  STDMETHODCALLTYPE GetNotifyEventHandle() = 0;
    virtual HRESULT STDMETHODCALLTYPE SetInterest(ULONGLONG, ULONGLONG) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetEvents(ULONG, void*, ULONG*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetInfo(void*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetOutput(IUnknown*, BOOL) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetOutputObjectToken(IUnknown**) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetOutputStream(IUnknown**) = 0;
    virtual HRESULT STDMETHODCALLTYPE Pause() = 0;
    virtual HRESULT STDMETHODCALLTYPE Resume() = 0;
    virtual HRESULT STDMETHODCALLTYPE SetVoice(IUnknown*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetVoice(IUnknown**) = 0;
    virtual HRESULT STDMETHODCALLTYPE Speak(LPCWSTR pwcs, DWORD dwFlags, ULONG* pulStreamNumber) = 0;
};

std::mutex g_ttsMutex;
ISpVoiceMinimal* g_ttsVoice = nullptr;

std::wstring StripMarkdownForSpeech(std::wstring const& raw) {
    std::wstring out;
    out.reserve(std::min<size_t>(raw.size(), 900));
    for (wchar_t ch : raw) {
        if (ch == L'*' || ch == L'`' || ch == L'#' || ch == L'_' || ch == L'~') continue;
        if (ch == L'\r' || ch == L'\n') out.push_back(L' ');
        else out.push_back(ch);
        if (out.size() >= 850) break;
    }
    return out;
}

void SpeakTextAsync(std::wstring const& text) {
    std::wstring clean = StripMarkdownForSpeech(text);
    if (clean.empty()) return;
    std::lock_guard lock(g_ttsMutex);
    if (!g_ttsVoice) {
        CoCreateInstance(kCLSID_SpVoiceLocal, nullptr, CLSCTX_ALL,
                         kIID_ISpVoiceLocal, (void**)&g_ttsVoice);
    }
    if (g_ttsVoice) {
        g_ttsVoice->Speak(clean.c_str(), 1u | 2u | 16u, nullptr);
    }
}

void StopSpeaking() {
    std::lock_guard lock(g_ttsMutex);
    if (g_ttsVoice) g_ttsVoice->Speak(L"", 1u | 2u, nullptr);
}

void ShutdownTts() {
    std::lock_guard lock(g_ttsMutex);
    if (g_ttsVoice) {
        g_ttsVoice->Speak(L"", 1u | 2u, nullptr);
        g_ttsVoice->Release();
        g_ttsVoice = nullptr;
    }
}

}  // namespace SiriAI

std::atomic<bool> g_recordingSettingsHotkey{false};

// Module:  src/08c_mac_spotlight.hpp
// Purpose: Built-in macOS 26 Tahoe Spotlight & Launchpad engine synced with Dock glass, Dual Light/Dark Icon Packs, smooth scrolling, Everything IPC + local file search, Calculator + Unit/Timezone converter, Quick Keys, Open Window Switcher, Clipboard history, Right-Click Add to Dock Stack, and Custom Global Keybindings.
// <<< MODULE_HEADER_END
