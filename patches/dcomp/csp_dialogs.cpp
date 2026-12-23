// The desktop's own file dialogs and file manager, shown by patches/desktop/csp-desktop. The launch scripts name it in
// CSPENGUIN_HELPER; when that is empty or fails, Wine's dialogs are used. The two talk through files in the temp folder.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commdlg.h>
#include <objbase.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <string>
#include <vector>

#include "csp_windows.h"

typedef std::vector<std::string> Strings;
struct Filter { std::wstring label, patterns; };

static BOOL (WINAPI *o_GetOpenFileNameW)(OPENFILENAMEW *);
static BOOL (WINAPI *o_GetSaveFileNameW)(OPENFILENAMEW *);
static HINSTANCE (WINAPI *o_ShellExecuteW)(HWND, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR, INT);
static HRESULT (WINAPI *o_CoCreateInstance)(REFCLSID, IUnknown *, DWORD, REFIID, void **);
static char *(CDECL *unix_name)(LPCWSTR);                   // Wine's own functions in kernel32
static WCHAR *(CDECL *dos_name)(LPCSTR);
static std::wstring g_helper, g_folder;                     // g_folder: where the last file was

static std::string utf8(const std::wstring &s)
{
    std::string out(WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0, nullptr, nullptr), 0);
    WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), &out[0], (int)out.size(), nullptr, nullptr);
    return out;
}

static std::string to_unix(const std::wstring &path)
{
    char *s = path.empty() ? nullptr : unix_name(path.c_str());
    std::string out = s ? s : "";
    if (s) HeapFree(GetProcessHeap(), 0, s);
    return out;
}

static std::wstring to_dos(const std::string &path)
{
    WCHAR *s = dos_name(path.c_str());
    std::wstring out = s ? s : L"";
    if (s) HeapFree(GetProcessHeap(), 0, s);
    return out;
}

static bool is_folder(const std::wstring &path)
{
    DWORD a = path.empty() ? INVALID_FILE_ATTRIBUTES : GetFileAttributesW(path.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

static bool read_file(const std::wstring &path, std::string &out)
{
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    out.resize(GetFileSize(f, nullptr));
    DWORD n = 0;
    ReadFile(f, &out[0], (DWORD)out.size(), &n, nullptr);
    out.resize(n);
    CloseHandle(f);
    return true;
}

/* Handles messages for up to 40 ms; false when the program is to end */
static bool wait_a_moment()
{
    MSG m;
    MsgWaitForMultipleObjects(0, nullptr, FALSE, 40, QS_ALLINPUT);
    while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
        if (m.message == WM_QUIT) {
            PostQuitMessage((int)m.wParam);
            return false;
        }
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    return true;
}

/* Shows the dialog and waits for it, with `owner` disabled as Windows does. False: show Wine's instead. */
static bool ask(HWND owner, std::string question, Strings &answer)
{
    static unsigned count;
    WCHAR temp[MAX_PATH];
    GetTempPathW(MAX_PATH, temp);
    std::wstring base = std::wstring(temp) + L"cspenguin-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(++count);
    std::wstring f_ask = base + L".ask", f_run = base + L".run", f_answer = base + L".answer";

    HWND top = owner ? GetAncestor(owner, GA_ROOT) : nullptr, active = GetActiveWindow();
    if (active && IsWindowVisible(active) && IsWindowEnabled(active)) top = active;             // a dialog of the program
    if (top) {
        RECT r;                                             // in X11's coordinates, which begin at the leftmost monitor
        GetWindowRect(top, &r);
        char line[128];
        wsprintfA(line, "parent\t%lx\nplace\t%ld %ld %ld %ld\n", (LONG)(LONG_PTR)GetPropW(top, L"__wine_x11_whole_window"),
                  r.left - GetSystemMetrics(SM_XVIRTUALSCREEN), r.top - GetSystemMetrics(SM_YVIRTUALSCREEN), r.right - r.left, r.bottom - r.top);
        question += line;
    }
    question += "\n";
    HANDLE f = CreateFileW(f_ask.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD n;
    WriteFile(f, question.data(), (DWORD)question.size(), &n, nullptr);
    CloseHandle(f);

    std::string ubase = to_unix(f_ask);
    ubase.resize(ubase.size() < 4 ? 0 : ubase.size() - 4);
    WCHAR wbase[1024] = {};
    MultiByteToWideChar(CP_UTF8, 0, ubase.c_str(), -1, wbase, 1024);
    std::wstring cmd = L"\"" + g_helper + L"\" dialog \"" + wbase + L"\"";
    STARTUPINFOW si = {sizeof(si)};
    PROCESS_INFORMATION pi = {};
    bool ok = CreateProcessW(g_helper.c_str(), &cmd[0], nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi);
    if (pi.hProcess) CloseHandle(pi.hProcess);
    if (pi.hThread) CloseHandle(pi.hThread);

    std::string reply, pid;
    if (ok) {
        bool enabled = top && !EnableWindow(top, FALSE), main_enabled = owner && owner != top && !EnableWindow(owner, FALSE);
        DWORD begin = GetTickCount(), looked = begin;
        while (!read_file(f_answer, reply)) {
            if (!wait_a_moment()) break;
            DWORD now = GetTickCount();
            if (now - looked < 1000) continue;
            looked = now;
            if (pid.empty() && !read_file(f_run, pid) && now - begin > 6000) break;             // did not start: no Python?
            if (!pid.empty()) {
                std::wstring proc = L"\\\\?\\unix\\proc\\" + std::wstring(pid.begin(), pid.end());
                if (GetFileAttributesW(proc.c_str()) == INVALID_FILE_ATTRIBUTES && !read_file(f_answer, reply)) break;
                if (!reply.empty()) break;
            }
        }
        if (main_enabled) EnableWindow(owner, TRUE);
        if (enabled) EnableWindow(top, TRUE);
        if (top) SetForegroundWindow(top);
    }
    for (auto *p : {&f_ask, &f_run, &f_answer}) DeleteFileW(p->c_str());
    for (size_t at = 0, end; (end = reply.find('\0', at)) != std::string::npos; at = end + 1) answer.push_back(reply.substr(at, end - at));
    csp_log("dialog: %s %s", answer.empty() ? "no answer" : answer[0].c_str(), answer.size() > 1 ? answer[1].c_str() : "");
    return !answer.empty() && (answer[0] == "ok" || answer[0] == "cancel");
}

static std::wstring lower(std::wstring s)
{
    CharLowerBuffW(&s[0], (DWORD)s.size());
    return s;
}

/* ".png" of "C:\x.y\a.PNG" */
static std::wstring extension(const std::wstring &path)
{
    size_t dot = path.rfind(L'.'), dir = path.find_last_of(L"\\/");
    return dot == std::wstring::npos || (dir != std::wstring::npos && dot < dir) ? L"" : lower(path.substr(dot));
}

static bool covers(const Filter &f, const std::wstring &path)
{
    std::wstring name = lower(path), all = lower(f.patterns) + L";";                            // Clip Studio has "*.tif;*tiff"
    if (extension(path).empty()) return false;
    for (size_t at = 0, end; (end = all.find(L';', at)) != std::wstring::npos; at = end + 1) {
        std::wstring tail = end > at + 1 && all[at] == L'*' ? all.substr(at + 1, end - at - 1) : L"";
        if (!tail.empty() && tail.find_first_of(L"*?") == std::wstring::npos && name.size() > tail.size()
            && !name.compare(name.size() - tail.size(), tail.size(), tail)) return true;
    }
    return false;
}

/* ".png" of "*.png;*.apng", "" of "*.*" */
static std::wstring first_extension(const Filter &f)
{
    std::wstring e = f.patterns.substr(0, f.patterns.find(L';'));
    return e.size() > 2 && e[0] == L'*' && e.find_first_of(L"*?", 1) == std::wstring::npos ? lower(e.substr(1)) : L"";
}

/* Name and format have to agree, however the desktop's dialog treats them: Clip Studio takes the format from the filter */
static void settle_format(std::wstring &path, DWORD &filter, DWORD before, const std::vector<Filter> &filters, const WCHAR *def)
{
    if (filters.empty()) return;
    if (before < 1 || before > filters.size()) before = 1;  // Clip Studio's movie export has 0
    if (filter < 1 || filter > filters.size()) filter = before;
    std::wstring ext = extension(path), own = first_extension(filters[filter - 1]);
    if (covers(filters[filter - 1], path)) return;
    DWORD other = 0;
    for (DWORD i = 0; !other && i < filters.size(); i++) if (covers(filters[i], path)) other = i + 1;
    if (other && filter == before) filter = other;                                              // typed another extension
    else if (other && !own.empty()) path.replace(path.size() - ext.size(), ext.size(), own);    // chose another format
    else if (!own.empty()) path += own;
    else if (ext.empty() && def && *def) path += std::wstring(L".") + def;
}

static bool replace_it(HWND owner, const std::wstring &path)
{
    WCHAR text[512] = {};
    LoadStringW(GetModuleHandleW(L"comdlg32.dll"), 119, text, 512);                             // IDS_OVERWRITEFILE
    std::wstring name = path.substr(path.find_last_of(L'\\') + 1);
    return MessageBoxW(owner, (name + L"\n\n" + (*text ? text : L"File already exists.\nDo you want to replace it?")).c_str(),
                       L"CLIP STUDIO", MB_YESNO | MB_ICONEXCLAMATION) == IDYES;
}

#define AVI2 L".avi2.avi"                                   // the file is called .avi, this only tells the two apart

/* More kinds of movies than Paint knows: csp-desktop goes by the end of the name, see csp_video.cpp */
static DWORD add_movie_formats(std::vector<Filter> &filters)
{
    static const struct { const WCHAR *codec, *label, *patterns; } more[] = {
        {L"h264", L"MP4 H.264 hardware", L"*.h264.mp4"}, {L"h265", L"MP4 H.265 hardware", L"*.h265.mp4"}, {L"av1", L"MP4 AV1 hardware", L"*.av1.mp4"},
        {L"", L"MKV H.264 software", L"*.mkv"},
        {L"h264", L"MKV H.264 hardware", L"*.h264.mkv"}, {L"h265", L"MKV H.265 hardware", L"*.h265.mkv"}, {L"av1", L"MKV AV1 hardware", L"*.av1.mkv"},
    };
    WCHAR can[64];                                          // what the installer found: "h264 h265 av1", or "none"
    DWORD n = GetEnvironmentVariableW(L"CSPENGUIN_MOVIE_FORMATS", can, 64);
    DWORD mp4 = 0, avi = 0;
    for (DWORD i = 0; i < filters.size(); i++) {
        if (lower(filters[i].patterns) == L"*.mp4") mp4 = i + 1;
        if (lower(filters[i].patterns) == L"*.avi") avi = i + 1;
    }
    if (!mp4) return 0;
    filters[mp4 - 1].label = L"MP4 H.264 software";
    for (auto &f : more) if (!n || n >= 64 || wcsstr(can, f.codec)) filters.push_back({f.label, f.patterns});
    if (avi) {                                              // Paint's own AVI export fails with Wine. ffmpeg changes to 2.0 at 1 GB
        filters[avi - 1].label = L"AVI 1.0 software, up to 1 GB";
        filters.push_back({L"AVI 2.0 software, over 1 GB", L"*" AVI2});
    }
    return mp4;
}

#define MEMORY HKEY_CURRENT_USER, L"Software\\CSPenguin", L"MovieFormat"

/* The kind of movie chosen last time, by its patterns; H.264 software if this computer does not offer it any more */
static DWORD last_movie_format(const std::vector<Filter> &filters, DWORD mp4, DWORD current)
{
    WCHAR last[64];
    DWORD size = sizeof last;
    if (RegGetValueW(MEMORY, RRF_RT_REG_SZ, nullptr, last, &size)) return current;
    for (DWORD i = 0; i < filters.size(); i++) if (filters[i].patterns == last) return i + 1;
    return mp4;
}

/* -1: not possible, show Wine's */
static int file_dialog(OPENFILENAMEW *o, bool save)
{
    if (g_helper.empty() || (o->Flags & (OFN_ENABLEHOOK | OFN_ENABLETEMPLATE | OFN_ENABLETEMPLATEHANDLE)) || !o->lpstrFile || o->nMaxFile < 2)
        return -1;
    std::vector<Filter> filters;
    for (const WCHAR *p = o->lpstrFilter; p && *p;) {
        std::wstring label = p, patterns = p + label.size() + 1;
        p += label.size() + patterns.size() + 2;
        filters.push_back({label, patterns});
    }
    DWORD own_filters = (DWORD)filters.size(), movie = save && csp_video_on() ? add_movie_formats(filters) : 0;
    std::wstring name = o->lpstrFile, folder = o->lpstrInitialDir ? o->lpstrInitialDir : L"";
    size_t cut = name.find_last_of(L"\\/");
    if (cut != std::wstring::npos) {
        folder = name.substr(0, cut + 1);
        name = name.substr(cut + 1);
    }
    if (!is_folder(folder)) folder = g_folder;
    DWORD filter = movie ? last_movie_format(filters, movie, o->nFilterIndex) : o->nFilterIndex;
    bool multiple = !save && (o->Flags & OFN_ALLOWMULTISELECT);
    std::vector<std::wstring> paths;
    std::wstring settled;
    bool avi = false;
    for (;;) {
        std::string q = std::string("kind\t") + (save ? "save" : "open") + "\ntitle\t" + utf8(o->lpstrTitle ? o->lpstrTitle : L"")
                        + "\nfolder\t" + to_unix(folder) + "\nname\t" + utf8(name) + "\ncurrent\t" + std::to_string(filter) + "\n";
        if (multiple) q += "multiple\t1\n";
        for (auto &f : filters) q += "filter\t" + utf8(f.label) + "\t" + utf8(f.patterns) + "\n";
        Strings answer;
        if (!ask(o->hwndOwner, q, answer)) return -1;
        if (answer[0] == "cancel" || answer.size() < 3) {
            if (movie) csp_video_named(L"");
            return FALSE;
        }
        paths.clear();
        for (size_t i = 2; i < answer.size(); i++) {
            paths.push_back(to_dos(answer[i]));
            if (paths.back().empty()) return -1;
        }
        DWORD before = filter, used = (DWORD)atoi(answer[1].c_str());
        if (!save) {
            if (used) filter = used;
            break;
        }
        std::wstring chosen = paths[0];
        filter = used;
        settle_format(paths[0], filter, before, filters, o->lpstrDefExt);
        settled = paths[0];
        std::wstring end = lower(settled);
        avi = movie && extension(end) == L".avi";
        if (avi && end.size() > wcslen(AVI2) && !end.compare(end.size() - wcslen(AVI2), wcslen(AVI2), AVI2)) paths[0].erase(paths[0].size() - 9, 5);
        if (paths[0] == chosen || !(o->Flags & OFN_OVERWRITEPROMPT) || GetFileAttributesW(paths[0].c_str()) == INVALID_FILE_ATTRIBUTES
            || replace_it(o->hwndOwner, paths[0])) break;                                       // else the desktop has asked already
        cut = settled.find_last_of(L'\\');
        folder = settled.substr(0, cut + 1);
        name = settled.substr(cut + 1);
    }

    if (movie) {
        std::wstring chosen;                                // *.mp4 also fits x.h265.mp4: the longest one counts
        for (auto &f : filters) if (covers(f, settled) && f.patterns.size() > chosen.size()) chosen = f.patterns;
        if (!chosen.empty()) RegSetKeyValueW(MEMORY, REG_SZ, chosen.c_str(), (DWORD)((chosen.size() + 1) * sizeof(WCHAR)));
    }
    if (movie && (avi || filter > own_filters || extension(paths[0]) == L".mkv")) {
        filter = movie;
        if (extension(paths[0]) != L".mp4") paths[0] += L".mp4";
    }
    if (movie && filter == movie) csp_video_named(paths[0]);
    std::wstring out = paths[0];
    cut = out.find_last_of(L'\\') + 1;
    g_folder = out.substr(0, cut);
    size_t offset = cut;
    if (paths.size() > 1) {                                 // folder, name, name, ...
        for (auto &p : paths) if (p.compare(0, cut, g_folder) || p.find(L'\\', cut) != std::wstring::npos) return -1;
        out = cut > 3 ? g_folder.substr(0, cut - 1) : g_folder;
        offset = out.size() + 1;
        for (auto &p : paths) out += L'\0' + p.substr(cut);
    }
    if (out.size() + 2 > o->nMaxFile) return -1;
    memcpy(o->lpstrFile, out.data(), out.size() * sizeof(WCHAR));
    o->lpstrFile[out.size()] = o->lpstrFile[out.size() + 1] = 0;
    o->nFileOffset = (WORD)offset;
    size_t dot = paths.size() > 1 ? std::wstring::npos : out.find_last_of(L'.');
    o->nFileExtension = dot == std::wstring::npos || dot < cut ? 0 : (WORD)(dot + 1);
    o->nFilterIndex = filter;
    if (o->lpstrFileTitle && o->nMaxFileTitle) lstrcpynW(o->lpstrFileTitle, paths[0].c_str() + cut, o->nMaxFileTitle);
    return TRUE;
}

static BOOL WINAPI my_GetOpenFileNameW(OPENFILENAMEW *o)
{
    int r = file_dialog(o, false);
    return r < 0 ? o_GetOpenFileNameW(o) : r;
}

static BOOL WINAPI my_GetSaveFileNameW(OPENFILENAMEW *o)
{
    int r = file_dialog(o, true);
    return r < 0 ? o_GetSaveFileNameW(o) : r;
}

/* IFileOpenDialog: Wine's object with three functions of its table replaced */
enum { SHOW = 3, GET_OPTIONS = 10, GET_FOLDER = 13, SET_TITLE = 17, GET_RESULT = 20, METHODS = 29 };

struct Dialog {
    void *table[METHODS], **real, *object;
    std::wstring title, chosen;
};
static std::vector<Dialog *> g_dialogs;

static Dialog *find_dialog(void *object)
{
    for (auto *d : g_dialogs) if (d->object == object) return d;
    return nullptr;
}

static HRESULT STDMETHODCALLTYPE dialog_SetTitle(IFileOpenDialog *self, LPCWSTR title)
{
    Dialog *d = find_dialog(self);
    d->title = title ? title : L"";
    return ((HRESULT (STDMETHODCALLTYPE *)(IFileOpenDialog *, LPCWSTR))d->real[SET_TITLE])(self, title);
}

static HRESULT STDMETHODCALLTYPE dialog_Show(IFileOpenDialog *self, HWND owner)
{
    Dialog *d = find_dialog(self);
    d->chosen.clear();
    FILEOPENDIALOGOPTIONS options = 0;
    self->GetOptions(&options);
    if (options & FOS_PICKFOLDERS) {
        std::wstring folder;
        IShellItem *item = nullptr;
        LPWSTR path = nullptr;
        if (SUCCEEDED(self->GetFolder(&item)) && item) {
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path) folder = path;
            CoTaskMemFree(path);
            item->Release();
        }
        Strings answer;
        if (ask(owner, "kind\tfolder\ntitle\t" + utf8(d->title) + "\nfolder\t" + to_unix(folder) + "\n", answer)) {
            if (answer[0] == "cancel" || answer.size() < 3) return HRESULT_FROM_WIN32(ERROR_CANCELLED);
            d->chosen = to_dos(answer[2]);
            if (!d->chosen.empty()) return S_OK;
        }
    }
    return ((HRESULT (STDMETHODCALLTYPE *)(IFileOpenDialog *, HWND))d->real[SHOW])(self, owner);
}

static HRESULT STDMETHODCALLTYPE dialog_GetResult(IFileOpenDialog *self, IShellItem **item)
{
    static auto create = (HRESULT (WINAPI *)(LPCWSTR, IBindCtx *, REFIID, void **))GetProcAddress(GetModuleHandleW(L"shell32.dll"), "SHCreateItemFromParsingName");
    Dialog *d = find_dialog(self);
    if (!d->chosen.empty() && create) return create(d->chosen.c_str(), nullptr, IID_IShellItem, (void **)item);
    return ((HRESULT (STDMETHODCALLTYPE *)(IFileOpenDialog *, IShellItem **))d->real[GET_RESULT])(self, item);
}

static HRESULT WINAPI my_CoCreateInstance(REFCLSID clsid, IUnknown *outer, DWORD context, REFIID iid, void **out)
{
    HRESULT hr = o_CoCreateInstance(clsid, outer, context, iid, out);
    if (FAILED(hr) || clsid != CLSID_FileOpenDialog || iid != IID_IFileOpenDialog) return hr;
    Dialog *d = find_dialog(*out);                          // an earlier one that was there and is gone
    if (!d) g_dialogs.push_back(d = new Dialog);
    d->title.clear();
    d->chosen.clear();
    d->object = *out;
    d->real = *(void ***)*out;
    memcpy(d->table, d->real, sizeof(d->table));
    d->table[SHOW] = (void *)dialog_Show;
    d->table[SET_TITLE] = (void *)dialog_SetTitle;
    d->table[GET_RESULT] = (void *)dialog_GetResult;
    *(void ***)*out = d->table;
    return hr;
}

/* A folder: in the desktop's file manager, by way of Wine's winebrowser and xdg-open */
static HINSTANCE WINAPI my_ShellExecuteW(HWND h, LPCWSTR verb, LPCWSTR file, LPCWSTR args, LPCWSTR dir, INT show)
{
    if (file && (!verb || !lstrcmpiW(verb, L"open") || !lstrcmpiW(verb, L"explore")) && is_folder(file)) {
        std::wstring quoted = std::wstring(L"\"") + file + L"\"";
        csp_log("folder: %ls", file);
        return o_ShellExecuteW(h, L"open", L"winebrowser.exe", quoted.c_str(), nullptr, show);
    }
    return o_ShellExecuteW(h, verb, file, args, dir, show);
}

std::string csp_unix_path(const std::wstring &path) { return to_unix(path); }

std::wstring csp_wide(const std::string &s)
{
    std::wstring out(MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0), 0);
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &out[0], (int)out.size());
    return out;
}

bool csp_run_helper(const std::wstring &arguments)
{
    if (g_helper.empty()) return false;
    std::wstring cmd = L"\"" + g_helper + L"\" " + arguments;
    STARTUPINFOW si = {sizeof(si)};
    PROCESS_INFORMATION pi = {};
    if (!CreateProcessW(g_helper.c_str(), &cmd[0], nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) return false;
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return true;
}

void csp_dialogs_init()
{
    WCHAR helper[1024];
    DWORD n = GetEnvironmentVariableW(L"CSPENGUIN_HELPER", helper, 1024);
    HMODULE k = GetModuleHandleW(L"kernel32.dll");
    unix_name = (decltype(unix_name))(void *)GetProcAddress(k, "wine_get_unix_file_name");
    dos_name = (decltype(dos_name))(void *)GetProcAddress(k, "wine_get_dos_file_name");
    if (!n || n >= 1024 || !unix_name || !dos_name) return;
    g_helper = L"\\\\?\\unix";
    for (WCHAR *p = helper; *p; p++) g_helper += *p == L'/' ? L'\\' : *p;
    if (GetFileAttributesW(g_helper.c_str()) == INVALID_FILE_ATTRIBUTES) {
        g_helper.clear();
        return csp_log("no helper at %ls", helper);
    }
    struct { const char *dll, *name; void *mine, **orig; } hooks[] = {
        {"comdlg32.dll", "GetOpenFileNameW", (void *)my_GetOpenFileNameW, (void **)&o_GetOpenFileNameW},
        {"comdlg32.dll", "GetSaveFileNameW", (void *)my_GetSaveFileNameW, (void **)&o_GetSaveFileNameW},
        {"ole32.dll",    "CoCreateInstance", (void *)my_CoCreateInstance, (void **)&o_CoCreateInstance},
        {"shell32.dll",  "ShellExecuteW",    (void *)my_ShellExecuteW,    (void **)&o_ShellExecuteW},
    };
    for (auto &h : hooks) csp_log("hook %s: %s", h.name, csp_hook(h.dll, h.name, h.mine, h.orig) ? "ok" : "not imported");
}
