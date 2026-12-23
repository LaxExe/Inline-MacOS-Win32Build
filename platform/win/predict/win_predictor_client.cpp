#include "platform/win/predict/win_predictor_client.h"
#include "core/predict/predictor_protocol.h"
#include "core/reliability/circuit_breaker.h"
#include "core/text/utf.h"
#include "platform/win/system/win_system.h"
#include <algorithm>
#include <chrono>
#include <vector>

using namespace predictor_protocol;

static bool fileExists(const std::wstring& p, uint64_t minSize = 1) {
    WIN32_FILE_ATTRIBUTE_DATA d;
    return GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &d) && !(d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
           ((static_cast<uint64_t>(d.nFileSizeHigh) << 32) | d.nFileSizeLow) >= minSize;
}

WinPredictorClient::WinPredictorClient() : ioEvent_(CreateEventW(nullptr, TRUE, FALSE, nullptr)), cancel_(CreateEventW(nullptr, TRUE, FALSE, nullptr)) {
    wchar_t self[1024];
    const std::wstring exe(self, GetModuleFileNameW(nullptr, self, 1024));
    const std::wstring dir = exe.substr(0, exe.find_last_of(L'\\'));
    for (const std::wstring& base : {dir, dir + L"\\..", dir + L"\\..\\gui"}) {
        if (helperPath_.empty() && fileExists(base + L"\\InlinePredictor.exe")) helperPath_ = base + L"\\InlinePredictor.exe";
        if (modelPath_.empty() && fileExists(base + L"\\models\\smollm2-135m.gguf", 1 << 20)) modelPath_ = base + L"\\models\\smollm2-135m.gguf";
    }
    available_ = !helperPath_.empty() && !modelPath_.empty();
}

WinPredictorClient::~WinPredictorClient() {
    cancel();
    shutdownHelper();
}

void WinPredictorClient::cancel() { SetEvent(cancel_.get()); }

bool WinPredictorClient::isReady() const { return available_ && !tripped_.load() && !currentPowerState().saver; }

bool WinPredictorClient::transfer(bool write, void* data, DWORD size, DWORD timeoutMs) {
    auto* p = static_cast<BYTE*>(data);
    const ULONGLONG deadline = GetTickCount64() + timeoutMs;
    while (size > 0) {
        OVERLAPPED ov = {};
        ov.hEvent = ioEvent_.get();
        ResetEvent(ov.hEvent);
        DWORD done = 0;
        const BOOL ok = write ? WriteFile(pipe_.get(), p, size, &done, &ov) : ReadFile(pipe_.get(), p, size, &done, &ov);
        if (!ok) {
            if (GetLastError() != ERROR_IO_PENDING) return false;
            const ULONGLONG now = GetTickCount64();
            const HANDLE waits[3] = {ov.hEvent, process_.get(), cancel_.get()};
            const DWORD w = WaitForMultipleObjects(3, waits, FALSE, now < deadline ? static_cast<DWORD>(deadline - now) : 0);
            if (w != WAIT_OBJECT_0) {
                CancelIoEx(pipe_.get(), &ov);
                GetOverlappedResult(pipe_.get(), &ov, &done, TRUE); // the buffer must outlive the operation
                return false;
            }
            if (!GetOverlappedResult(pipe_.get(), &ov, &done, FALSE)) return false;
        }
        if (done == 0) return false;
        p += done;
        size -= done;
    }
    return true;
}

bool WinPredictorClient::ensureStarted() {
    if (tripped_.load() || !available_ || WaitForSingleObject(cancel_.get(), 0) == WAIT_OBJECT_0) return false;
    if (process_.valid()) {
        if (WaitForSingleObject(process_.get(), 0) == WAIT_TIMEOUT) return true;
        DWORD code = 1;
        GetExitCodeProcess(process_.get(), &code);
        close(code != 0); // exit code 0 is the helper giving memory back after ten idle minutes
        if (tripped_.load()) return false;
    }

    static std::atomic<unsigned> serial{0};
    const std::wstring name = L"\\\\.\\pipe\\InlinePredictor-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(++serial);
    pipe_.reset(CreateNamedPipeW(name.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
                                 PIPE_TYPE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1, 16384, 16384, 0, nullptr));
    if (!pipe_.valid()) return false;
    SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
    UniqueHandle child(CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, &inherit, OPEN_EXISTING, 0, nullptr));
    if (!child.valid()) { pipe_.reset(); return false; }

    // Pass exactly one handle to the child, and tie its lifetime to ours.
    SIZE_T attrSize = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attrSize);
    std::vector<BYTE> attrs(attrSize);
    auto* list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attrs.data());
    HANDLE handle = child.get();
    if (!InitializeProcThreadAttributeList(list, 1, 0, &attrSize) ||
        !UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, &handle, sizeof(handle), nullptr, nullptr)) {
        pipe_.reset();
        return false;
    }
    STARTUPINFOEXW si = {};
    si.StartupInfo.cb = sizeof(si);
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    si.StartupInfo.hStdInput = si.StartupInfo.hStdOutput = handle;
    si.lpAttributeList = list;
    std::wstring cmd = L"\"" + helperPath_ + L"\" \"" + modelPath_ + L"\"";
    PROCESS_INFORMATION pi = {};
    const BOOL ok = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE,
                                   CREATE_NO_WINDOW | CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT | BELOW_NORMAL_PRIORITY_CLASS,
                                   nullptr, nullptr, &si.StartupInfo, &pi);
    DeleteProcThreadAttributeList(list);
    if (!ok) { pipe_.reset(); return false; }

    job_.reset(CreateJobObjectW(nullptr, nullptr));
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits = {};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    SetInformationJobObject(job_.get(), JobObjectExtendedLimitInformation, &limits, sizeof(limits));
    AssignProcessToJobObject(job_.get(), pi.hProcess);
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    process_.reset(pi.hProcess);
    running_.store(true);
    warm_ = false;
    return true;
}

void WinPredictorClient::close(bool crashed) {
    pipe_.reset(); // the helper exits when its pipe closes
    if (process_.valid() && WaitForSingleObject(process_.get(), 200) != WAIT_OBJECT_0) TerminateProcess(process_.get(), 1);
    process_.reset();
    job_.reset();
    running_.store(false);
    if (!crashed) return;
    const int64_t now = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    crashes_.push_back(now);
    if (crashes_.size() > 8) crashes_.pop_front();
    if (circuitBreakerShouldTrip(crashes_, now, 2, 300000)) tripped_.store(true); // third failure in five minutes
}

void WinPredictorClient::shutdownHelper() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (process_.valid()) {
        RequestHeader bye;
        bye.op = kShutdown;
        transfer(true, &bye, sizeof(bye), 100);
    }
    close(false);
}

PredictionResult WinPredictorClient::predict(uint64_t generation, const std::wstring& context, const std::wstring& partial, int maxWords) {
    PredictionResult out;
    out.fromLLM = true;
    std::lock_guard<std::mutex> lock(mutex_);
    if (!ensureStarted()) return out;

    std::string ctx = wideToUtf8(context), part = wideToUtf8(partial);
    if (part.size() > kMaxPartialBytes) return out;
    if (ctx.size() > kMaxContextBytes) {
        size_t cut = ctx.size() - kMaxContextBytes;
        while (cut < ctx.size() && (static_cast<unsigned char>(ctx[cut]) & 0xC0) == 0x80) ++cut; // keep characters whole
        ctx.erase(0, cut);
    }
    RequestHeader req;
    req.maxWords = static_cast<uint8_t>(std::clamp(maxWords, 1, 6));
    req.generation = generation;
    req.contextLen = static_cast<uint32_t>(ctx.size());
    req.partialLen = static_cast<uint32_t>(part.size());

    // The first request also pays for loading the model from disk.
    const DWORD timeout = warm_ ? 400 : 15000;
    ResponseHeader resp;
    std::string text;
    bool ok = transfer(true, &req, sizeof(req), timeout) && (ctx.empty() || transfer(true, ctx.data(), req.contextLen, timeout)) &&
              (part.empty() || transfer(true, part.data(), req.partialLen, timeout)) && transfer(false, &resp, sizeof(resp), timeout) &&
              resp.magic == kResponseMagic && resp.textLen <= kMaxReplyBytes;
    if (ok && resp.textLen > 0) {
        text.resize(resp.textLen);
        ok = transfer(false, text.data(), resp.textLen, timeout);
    }
    if (!ok) {
        close(WaitForSingleObject(cancel_.get(), 0) != WAIT_OBJECT_0);
        return out;
    }
    warm_ = true;
    if (resp.generation != generation) return out;
    out.text = utf8ToWide(text);
    out.confidence = resp.confidence;
    out.latencyUs = resp.latencyUs;
    out.wordCount = 1 + static_cast<int>(std::count(out.text.begin(), out.text.end(), L' '));
    if (resp.latencyUs > 0) latencyMs_.store(std::max<int64_t>(1, resp.latencyUs / 1000));
    return out;
}
