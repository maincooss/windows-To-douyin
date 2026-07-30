#include <windows.h>
#include <tlhelp32.h>
#include <string>
#include <vector>
#include <unordered_map>
#include <fstream>
#include <sstream>
#include <algorithm>

struct Config {
    std::wstring chromePath;
    std::wstring userDataDir;
    std::vector<std::wstring> channels;
    UINT shutdownVk = VK_NUMPAD9;
    std::wstring shutdownKeyText = L"NUMPAD9";
    int recommendClickX = 40;
    int recommendClickY = 160;
    int clickDelayMs = 3000;      // 启动后等待多少毫秒再点击「推荐」
    int fullscreenDelayMs = 8000; // 点击「推荐」后再等待多少毫秒按 H
};

static Config g_cfg;

static std::wstring trim(const std::wstring& s) {
    const wchar_t* ws = L" \t\r\n";
    const size_t b = s.find_first_not_of(ws);
    if (b == std::wstring::npos) return L"";
    const size_t e = s.find_last_not_of(ws);
    return s.substr(b, e - b + 1);
}

static std::wstring utf8ToWide(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), w.data(), n);
    return w;
}

static std::wstring upper(const std::wstring& in) {
    std::wstring out = in;
    std::transform(out.begin(), out.end(), out.begin(), ::towupper);
    return out;
}

static UINT parseVk(const std::wstring& key) {
    std::wstring k = upper(trim(key));
    if (k.empty()) return VK_NUMPAD9;

    if (k.size() == 1) {
        if (k[0] >= L'A' && k[0] <= L'Z') return (UINT)k[0];
        if (k[0] >= L'0' && k[0] <= L'9') return (UINT)k[0];
    }

    if (k.rfind(L"NUMPAD", 0) == 0 && k.size() == 7 && k[6] >= L'0' && k[6] <= L'9') {
        return VK_NUMPAD0 + (k[6] - L'0');
    }
    if (k.size() >= 2 && k[0] == L'F') {
        int f = _wtoi(k.substr(1).c_str());
        if (f >= 1 && f <= 12) return VK_F1 + (f - 1);
    }

    static const std::unordered_map<std::wstring, UINT> table = {
        {L"ESC", VK_ESCAPE}, {L"ENTER", VK_RETURN}, {L"SPACE", VK_SPACE},
        {L"LEFT", VK_LEFT}, {L"RIGHT", VK_RIGHT}, {L"UP", VK_UP}, {L"DOWN", VK_DOWN},
        {L"TAB", VK_TAB}, {L"BACKSPACE", VK_BACK}, {L"DELETE", VK_DELETE},
        {L"HOME", VK_HOME}, {L"END", VK_END}, {L"PGUP", VK_PRIOR}, {L"PGDN", VK_NEXT},
        {L"INS", VK_INSERT}
    };
    auto it = table.find(k);
    if (it != table.end()) return it->second;

    if (std::all_of(k.begin(), k.end(), iswdigit)) {
        int v = _wtoi(k.c_str());
        if (v >= 0 && v <= 255) return (UINT)v;
    }

    return VK_NUMPAD9;
}

static bool loadConfig(Config& cfg) {
    std::ifstream in("config.txt", std::ios::binary);
    if (!in) return false;

    std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (content.size() >= 3 && (unsigned char)content[0] == 0xEF && (unsigned char)content[1] == 0xBB && (unsigned char)content[2] == 0xBF) {
        content.erase(0, 3);
    }

    std::istringstream ss(content);
    std::string line;
    while (std::getline(ss, line)) {
        std::wstring wline = trim(utf8ToWide(line));
        if (wline.empty() || wline[0] == L'#') continue;
        auto pos = wline.find(L'=');
        if (pos == std::wstring::npos) continue;
        std::wstring key = trim(wline.substr(0, pos));
        std::wstring val = trim(wline.substr(pos + 1));

        if (key == L"chromePath") cfg.chromePath = val;
        else if (key == L"userDataDir") cfg.userDataDir = val;
        else if (key == L"channels") {
            cfg.channels.clear();
            size_t start = 0;
            while (start <= val.size()) {
                size_t p = val.find(L'|', start);
                std::wstring u = trim(val.substr(start, p == std::wstring::npos ? std::wstring::npos : p - start));
                if (!u.empty()) cfg.channels.push_back(u);
                if (p == std::wstring::npos) break;
                start = p + 1;
            }
        } else if (key == L"shutdownKey") {
            cfg.shutdownKeyText = val;
            cfg.shutdownVk = parseVk(val);
        } else if (key == L"recommendClickX") cfg.recommendClickX = _wtoi(val.c_str());
        else if (key == L"recommendClickY") cfg.recommendClickY = _wtoi(val.c_str());
        else if (key == L"clickDelayMs") cfg.clickDelayMs = _wtoi(val.c_str());
        else if (key == L"fullscreenDelayMs") cfg.fullscreenDelayMs = _wtoi(val.c_str());
    }

    if (cfg.channels.empty()) {
        cfg.channels.push_back(L"https://www.douyin.com/jingxuan");
    }

    // 防止配置成负数或过小
    if (cfg.clickDelayMs < 500) cfg.clickDelayMs = 500;
    if (cfg.fullscreenDelayMs < 500) cfg.fullscreenDelayMs = 500;

    return !cfg.chromePath.empty() && !cfg.userDataDir.empty();
}

static bool isChromeName(const std::wstring& exe) {
    return upper(exe) == L"CHROME.EXE";
}

static std::vector<DWORD> listChromePids() {
    std::vector<DWORD> pids;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return pids;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            if (isChromeName(pe.szExeFile)) pids.push_back(pe.th32ProcessID);
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return pids;
}

static void killAllChrome() {
    for (DWORD pid : listChromePids()) {
        HANDLE hp = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pid);
        if (hp) {
            TerminateProcess(hp, 0);
            CloseHandle(hp);
        }
    }
}

static bool waitChromeGone(DWORD timeoutMs) {
    ULONGLONG start = GetTickCount64();
    while (GetTickCount64() - start < timeoutMs) {
        if (listChromePids().empty()) return true;
        Sleep(120);
    }
    return listChromePids().empty();
}

struct WinFindCtx { DWORD pid; HWND hwnd; };

static BOOL CALLBACK enumWinForPid(HWND hwnd, LPARAM lParam) {
    auto* ctx = (WinFindCtx*)lParam;
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == ctx->pid && IsWindowVisible(hwnd) && GetWindow(hwnd, GW_OWNER) == nullptr) {
        ctx->hwnd = hwnd;
        return FALSE;
    }
    return TRUE;
}

static HWND findMainWindowForPid(DWORD pid) {
    WinFindCtx ctx{ pid, nullptr };
    EnumWindows(enumWinForPid, (LPARAM)&ctx);
    return ctx.hwnd;
}

static bool bringToFront(HWND hwnd) {
    if (!hwnd) return false;
    ShowWindow(hwnd, SW_RESTORE);
    SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
    SetWindowPos(hwnd, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
    SetForegroundWindow(hwnd);
    return true;
}

static void simulateClick(int x, int y) {
    int screenW = GetSystemMetrics(SM_CXSCREEN);
    int screenH = GetSystemMetrics(SM_CYSCREEN);
    if (screenW <= 0 || screenH <= 0) return;

    LONG absX = (LONG)((x * 65535.0) / screenW);
    LONG absY = (LONG)((y * 65535.0) / screenH);

    INPUT inputs[3] = {};
    inputs[0].type = INPUT_MOUSE;
    inputs[0].mi.dx = absX;
    inputs[0].mi.dy = absY;
    inputs[0].mi.dwFlags = MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_MOVE;

    inputs[1].type = INPUT_MOUSE;
    inputs[1].mi.dwFlags = MOUSEEVENTF_LEFTDOWN;

    inputs[2].type = INPUT_MOUSE;
    inputs[2].mi.dwFlags = MOUSEEVENTF_LEFTUP;

    SendInput(3, inputs, sizeof(INPUT));
}

static void simulateKey(WORD vk) {
    INPUT inputs[2] = {};
    inputs[0].type = INPUT_KEYBOARD;
    inputs[0].ki.wVk = vk;
    inputs[1].type = INPUT_KEYBOARD;
    inputs[1].ki.wVk = vk;
    inputs[1].ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(2, inputs, sizeof(INPUT));
}

static void autoClickRecommendAndFullscreen() {
    Sleep(g_cfg.clickDelayMs);                          // 可配置：等待页面加载后再点击
    simulateClick(g_cfg.recommendClickX, g_cfg.recommendClickY);
    Sleep(g_cfg.fullscreenDelayMs);                     // 可配置：点击后再等待多久按 H
    simulateKey('H');
}

static bool launchChrome(const std::wstring& url, DWORD& outPid, HWND& outHwnd) {
    std::wstring cmd = L"\"" + g_cfg.chromePath + L"\" --kiosk --user-data-dir=\"" + g_cfg.userDataDir + L"\" " + url;
    std::vector<wchar_t> buf(cmd.begin(), cmd.end());
    buf.push_back(L'\0');

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    BOOL ok = CreateProcessW(nullptr, buf.data(), nullptr, nullptr, FALSE, CREATE_UNICODE_ENVIRONMENT, nullptr, nullptr, &si, &pi);
    if (!ok) return false;

    outPid = pi.dwProcessId;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);

    ULONGLONG start = GetTickCount64();
    outHwnd = nullptr;
    while (GetTickCount64() - start < 10000) {
        outHwnd = findMainWindowForPid(outPid);
        if (outHwnd) return true;
        Sleep(150);
    }
    return false;
}

static bool startPageWithRetry(int retry = 2) {
    const std::wstring url = L"https://www.douyin.com/jingxuan";

    for (int i = 0; i <= retry; ++i) {
        killAllChrome();
        waitChromeGone(5000);
        DWORD pid = 0;
        HWND hwnd = nullptr;
        if (launchChrome(url, pid, hwnd)) {
            bringToFront(hwnd);
            autoClickRecommendAndFullscreen();
            return true;
        }
        Sleep(500);
    }
    return false;
}

static void doShutdown() {
    wchar_t cmd[] = L"shutdown /s /t 0 /f";
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(nullptr, cmd, nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
}

int WINAPI wWinMain(_In_ HINSTANCE hInstance, _In_opt_ HINSTANCE hPrevInstance, _In_ LPWSTR lpCmdLine, _In_ int nShowCmd) {
    UNREFERENCED_PARAMETER(hInstance);
    UNREFERENCED_PARAMETER(hPrevInstance);
    UNREFERENCED_PARAMETER(lpCmdLine);
    UNREFERENCED_PARAMETER(nShowCmd);

    if (!loadConfig(g_cfg)) {
        MessageBoxW(nullptr, L"config.txt 配置无效或缺失。", L"Douyin Kiosk", MB_ICONERROR);
        return 1;
    }

    if (!startPageWithRetry(2)) {
        MessageBoxW(nullptr, L"启动 Chrome 失败。", L"Douyin Kiosk", MB_ICONERROR);
    }

    RegisterHotKey(nullptr, 1, MOD_NOREPEAT, VK_LEFT);
    RegisterHotKey(nullptr, 2, MOD_NOREPEAT, VK_RIGHT);
    RegisterHotKey(nullptr, 3, MOD_NOREPEAT, g_cfg.shutdownVk);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (msg.message == WM_HOTKEY) {
            switch (msg.wParam) {
            case 1:
            case 2:
                startPageWithRetry(2);
                break;
            case 3:
                doShutdown();
                break;
            default:
                break;
            }
        }
    }

    UnregisterHotKey(nullptr, 1);
    UnregisterHotKey(nullptr, 2);
    UnregisterHotKey(nullptr, 3);
    return 0;
}
