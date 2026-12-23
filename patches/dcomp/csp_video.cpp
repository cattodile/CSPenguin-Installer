// Movie export. Paint gives an IMFSinkWriter packed I420 frames and 16-bit sound, and asks for H.264 and AAC. Wine's
// encoder drops the last frames and ignores the bit rate, so csp-desktop passes them to ffmpeg. No ffmpeg: Wine's writer.
#include <winsock2.h>
#include <ws2tcpip.h>
#include "csp_windows.h"
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <algorithm>
#include <string>
#include <vector>

typedef HRESULT (WINAPI *CreateWriter)(LPCWSTR, IMFByteStream *, IMFAttributes *, IMFSinkWriter **);
typedef HRESULT (WINAPI *CreateFileStream)(MF_FILE_ACCESSMODE, MF_FILE_OPENMODE, MF_FILE_FLAGS, LPCWSTR, IMFByteStream **);
static CreateWriter o_CreateWriter;
static CreateFileStream o_CreateFile;
static IMFByteStream *g_stream;                             // the last file opened for writing, only compared
static std::wstring g_stream_path;
static std::wstring g_name;                                 // chosen in the dialog before Paint makes the movie (animation)
static UINT32 g_unnamed;                                    // bit rate of a movie made before the dialog (timelapse)
static FARPROC (WINAPI *o_GetProcAddress)(HMODULE, LPCSTR);

static UINT32 number(IMFMediaType *t, REFGUID key)
{
    UINT32 v = 0;
    t->GetUINT32(key, &v);
    return v;
}

static bool is_type(IMFMediaType *t, REFGUID key, REFGUID wanted)
{
    GUID g;
    return t && SUCCEEDED(t->GetGUID(key, &g)) && g == wanted;
}

struct Writer : IMFSinkWriter {
    struct Stream { IMFMediaType *out, *in; };
    LONG refs = 1;
    std::wstring url, path;
    IMFByteStream *stream;                                  // Paint has opened the file already, its url is just ".mp4"
    IMFAttributes *attributes;
    IMFSinkWriter *wine = nullptr;                          // takes over when the helper cannot
    std::vector<Stream> streams;
    SOCKET link = INVALID_SOCKET;
    bool finished = false;

    Writer(LPCWSTR u, const std::wstring &p, IMFByteStream *s, IMFAttributes *a) : url(u), path(p), stream(s), attributes(a)
    {
        if (s) s->AddRef();
        if (a) a->AddRef();
    }
    ~Writer()
    {
        if (link != INVALID_SOCKET) {
            if (!finished) send_all("c\0\0\0\0", 5);        // cancelled; without this the helper takes it for a crash and keeps the movie
            closesocket(link);
        }
        for (auto &s : streams) { s.out->Release(); if (s.in) s.in->Release(); }
        if (stream) stream->Release();
        if (attributes) attributes->Release();
        if (wine) wine->Release();
    }

    bool send_all(const void *data, size_t size)
    {
        for (const char *p = (const char *)data; size;) {
            int n = send(link, p, (int)std::min(size, (size_t)1 << 20), 0);
            if (n <= 0) return false;
            p += n;
            size -= n;
        }
        return true;
    }

    std::string line(int seconds)
    {
        std::string out;
        DWORD ms = seconds * 1000;
        setsockopt(link, SOL_SOCKET, SO_RCVTIMEO, (char *)&ms, sizeof(ms));
        for (char c; recv(link, &c, 1, 0) == 1 && c != '\n';) out += c;
        return out;
    }

    /* the helper connects to a port of this computer and names the token it was started with */
    bool connect_helper()
    {
        WSADATA wsa;
        sockaddr_in at = {AF_INET};
        int size = sizeof(at);
        GUID token;
        if (WSAStartup(MAKEWORD(2, 2), &wsa) || FAILED(CoCreateGuid(&token))) return false;
        SOCKET door = socket(AF_INET, SOCK_STREAM, 0);
        at.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        std::string name;
        for (BYTE b : *(BYTE (*)[16])&token) { char hex[3]; wsprintfA(hex, "%02x", b); name += hex; }
        bool ok = !bind(door, (sockaddr *)&at, sizeof(at)) && !listen(door, 1) && !getsockname(door, (sockaddr *)&at, &size);
        if (ok && csp_run_helper(L"encode " + std::to_wstring(ntohs(at.sin_port)) + L" " + std::wstring(name.begin(), name.end()))) {
            fd_set set;
            timeval limit = {8, 0};
            FD_ZERO(&set);
            FD_SET(door, &set);
            if (select(0, &set, nullptr, nullptr, &limit) == 1) link = accept(door, nullptr, nullptr);
        }
        closesocket(door);
        return link != INVALID_SOCKET && line(5) == name;
    }

    bool start()
    {
        std::string job = "path\t" + csp_unix_path(path) + "\nname\t" + csp_unix_path(g_name.empty() ? path : g_name) + "\n";
        bool video = false;
        for (auto &s : streams) {
            char text[160];
            if (is_type(s.out, MF_MT_SUBTYPE, MFVideoFormat_H264) && is_type(s.in, MF_MT_SUBTYPE, MFVideoFormat_I420) && !video) {
                UINT64 size = 0, rate = 0;
                s.out->GetUINT64(MF_MT_FRAME_SIZE, &size);
                s.out->GetUINT64(MF_MT_FRAME_RATE, &rate);
                video = size && rate;
                wsprintfA(text, "video\t%u %u %u %u %u\n", (UINT32)(size >> 32), (UINT32)size, (UINT32)(rate >> 32), (UINT32)rate,
                          number(s.out, MF_MT_AVG_BITRATE));
            } else if (is_type(s.out, MF_MT_SUBTYPE, MFAudioFormat_AAC) && is_type(s.in, MF_MT_SUBTYPE, MFAudioFormat_PCM)
                       && number(s.in, MF_MT_AUDIO_BITS_PER_SAMPLE) == 16) {
                wsprintfA(text, "sound\t%u %u %u\n", number(s.in, MF_MT_AUDIO_SAMPLES_PER_SECOND), number(s.in, MF_MT_AUDIO_NUM_CHANNELS),
                          number(s.out, MF_MT_AUDIO_AVG_BYTES_PER_SECOND) * 8);
            } else return false;
            job += text;
        }
        if (!video || !connect_helper()) return false;
        job += "\n";
        std::string answer = send_all(job.data(), job.size()) ? line(60) : "";
        csp_log("movie: %s", answer.c_str());
        return answer.compare(0, 3, "ok ") == 0;
    }

    HRESULT use_wine()
    {
        csp_log("movie: Wine's encoder");
        if (link != INVALID_SOCKET) closesocket(link);
        link = INVALID_SOCKET;
        HRESULT hr = o_CreateWriter(url.c_str(), stream, attributes, &wine);
        for (DWORD i = 0, n; SUCCEEDED(hr) && i < streams.size(); i++) {
            hr = wine->AddStream(streams[i].out, &n);
            if (SUCCEEDED(hr) && streams[i].in) hr = wine->SetInputMediaType(n, streams[i].in, nullptr);
        }
        return SUCCEEDED(hr) ? wine->BeginWriting() : hr;
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void **out) override
    {
        *out = id == __uuidof(IUnknown) || id == __uuidof(IMFSinkWriter) ? this : nullptr;
        if (!*out) return E_NOINTERFACE;
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&refs); }
    ULONG STDMETHODCALLTYPE Release() override
    {
        ULONG n = InterlockedDecrement(&refs);
        if (!n) delete this;
        return n;
    }
    HRESULT STDMETHODCALLTYPE AddStream(IMFMediaType *type, DWORD *index) override
    {
        if (!type || !index) return E_POINTER;
        type->AddRef();
        *index = (DWORD)streams.size();
        streams.push_back({type, nullptr});
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE SetInputMediaType(DWORD i, IMFMediaType *type, IMFAttributes *) override
    {
        if (i >= streams.size() || !type) return MF_E_INVALIDSTREAMNUMBER;
        type->AddRef();
        if (streams[i].in) streams[i].in->Release();
        streams[i].in = type;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE BeginWriting() override { return start() ? S_OK : use_wine(); }
    HRESULT STDMETHODCALLTYPE WriteSample(DWORD i, IMFSample *sample) override
    {
        if (wine) return wine->WriteSample(i, sample);
        if (i >= streams.size() || !sample) return MF_E_INVALIDSTREAMNUMBER;
        IMFMediaBuffer *buffer;
        BYTE *data;
        DWORD size = 0;
        HRESULT hr = sample->ConvertToContiguousBuffer(&buffer);
        if (FAILED(hr)) return hr;
        if (SUCCEEDED(hr = buffer->Lock(&data, nullptr, &size))) {
            char head[5] = {is_type(streams[i].in, MF_MT_MAJOR_TYPE, MFMediaType_Video) ? 'v' : 's'};
            memcpy(head + 1, &size, 4);
            if (!send_all(head, 5) || !send_all(data, size)) hr = E_FAIL;
            buffer->Unlock();
        }
        buffer->Release();
        return hr;
    }
    HRESULT STDMETHODCALLTYPE SendStreamTick(DWORD i, LONGLONG t) override { return wine ? wine->SendStreamTick(i, t) : S_OK; }
    HRESULT STDMETHODCALLTYPE PlaceMarker(DWORD i, LPVOID c) override { return wine ? wine->PlaceMarker(i, c) : S_OK; }
    HRESULT STDMETHODCALLTYPE NotifyEndOfSegment(DWORD i) override { return wine ? wine->NotifyEndOfSegment(i) : S_OK; }
    HRESULT STDMETHODCALLTYPE Flush(DWORD i) override { return wine ? wine->Flush(i) : S_OK; }
    HRESULT STDMETHODCALLTYPE Finalize() override
    {
        if (wine) return wine->Finalize();
        std::string answer = send_all("e\0\0\0\0", 5) ? line(0) : "";
        finished = true;
        csp_log("movie finished: %s", answer.c_str());
        g_unnamed = 0;
        for (auto &s : streams) if (is_type(s.out, MF_MT_MAJOR_TYPE, MFMediaType_Video)) g_unnamed = std::max(number(s.out, MF_MT_AVG_BITRATE), 1u);
        if (!g_name.empty() && g_name != path) csp_video_named(std::wstring(g_name));
        g_name.clear();
        return answer == "ok" ? S_OK : E_FAIL;
    }
    HRESULT STDMETHODCALLTYPE GetServiceForStream(DWORD i, REFGUID s, REFIID id, LPVOID *out) override
    {
        return wine ? wine->GetServiceForStream(i, s, id, out) : MF_E_UNSUPPORTED_SERVICE;
    }
    HRESULT STDMETHODCALLTYPE GetStatistics(DWORD i, MF_SINK_WRITER_STATISTICS *out) override
    {
        return wine ? wine->GetStatistics(i, out) : E_NOTIMPL;
    }
};

static HRESULT WINAPI my_CreateWriter(LPCWSTR url, IMFByteStream *stream, IMFAttributes *attributes, IMFSinkWriter **out)
{
    if (!url || !out || (stream && stream != g_stream)) return o_CreateWriter(url, stream, attributes, out);
    *out = new Writer(url, stream ? g_stream_path : url, stream, attributes);
    return S_OK;
}

static HRESULT WINAPI my_CreateFile(MF_FILE_ACCESSMODE access, MF_FILE_OPENMODE mode, MF_FILE_FLAGS flags, LPCWSTR path, IMFByteStream **out)
{
    HRESULT hr = o_CreateFile(access, mode, flags, path, out);
    if (SUCCEEDED(hr) && access != MF_ACCESSMODE_READ) g_stream = *out, g_stream_path = path;
    return hr;
}

static FARPROC WINAPI my_GetProcAddress(HMODULE dll, LPCSTR name)
{
    FARPROC f = o_GetProcAddress(dll, name);
    if (!f || !((ULONG_PTR)name >> 16) || strncmp(name, "MFCreate", 8)) return f;
    if (!strcmp(name, "MFCreateFile")) {
        o_CreateFile = (CreateFileStream)(void *)f;
        return (FARPROC)(void *)my_CreateFile;
    }
    if (strcmp(name, "MFCreateSinkWriterFromURL")) return f;
    o_CreateWriter = (CreateWriter)(void *)f;
    return (FARPROC)(void *)my_CreateWriter;
}

/* Paint makes its movies in a temporary file and copies that to the chosen name: then the helper finishes it there */
void csp_video_named(const std::wstring &path)
{
    if (g_unnamed && !path.empty()) csp_run_helper(L"convert " + std::to_wstring(g_unnamed) + L" \"" + csp_wide(csp_unix_path(path)) + L"\"");
    else g_name = path;
    g_unnamed = 0;
}

bool csp_video_on()
{
    WCHAR env[8];
    return !(GetEnvironmentVariableW(L"CSPENGUIN_VIDEO_FIX", env, 8) == 1 && *env == L'0');
}

void csp_video_init()
{
    if (!csp_video_on()) return;
    csp_log("hook movies: %s", csp_hook("kernel32.dll", "GetProcAddress", (void *)my_GetProcAddress, (void **)&o_GetProcAddress) ? "ok" : "no");
}
