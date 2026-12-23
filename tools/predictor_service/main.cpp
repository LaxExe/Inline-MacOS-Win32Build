#include "core/predict/llm_predictor.h"
#include "core/predict/predictor_protocol.h"
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>
#include <filesystem>

#ifdef _WIN32
#include "platform/win/win_common.h"
#else
#include <poll.h>
#include <pthread/qos.h>
#include <unistd.h>
#endif

using namespace predictor_protocol;

// Byte channel to the parent: anonymous pipes on macOS, one duplex named pipe on Windows. Windows must not go
// through C stdio here, because text mode would rewrite any 0x0A byte and corrupt the frames.
#ifdef _WIN32
static bool readExact(void* buf, size_t len) {
    auto* p = static_cast<uint8_t*>(buf);
    for (DWORD n = 0; len > 0; p += n, len -= n) {
        if (!ReadFile(GetStdHandle(STD_INPUT_HANDLE), p, static_cast<DWORD>(len), &n, nullptr) || n == 0) return false;
    }
    return true;
}
static bool writeExact(const void* buf, size_t len) {
    const auto* p = static_cast<const uint8_t*>(buf);
    for (DWORD n = 0; len > 0; p += n, len -= n) {
        if (!WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), p, static_cast<DWORD>(len), &n, nullptr) || n == 0) return false;
    }
    return true;
}
static bool waitForRequest(int timeoutMs) {
    for (int waited = 0; waited < timeoutMs;) {
        DWORD available = 0;
        if (!PeekNamedPipe(GetStdHandle(STD_INPUT_HANDLE), nullptr, 0, nullptr, &available, nullptr)) return false;
        if (available > 0) return true;
        const int nap = waited < 2000 ? 2 : 15; // stay responsive while typing, near-zero CPU when idle
        Sleep(static_cast<DWORD>(nap));
        waited += nap;
    }
    return false;
}
#else
static bool readExact(void* buf, size_t len) {
    auto* p = static_cast<uint8_t*>(buf);
    for (ssize_t n = 0; len > 0; p += n, len -= static_cast<size_t>(n)) {
        n = ::read(STDIN_FILENO, p, len);
        if (n <= 0) return false;
    }
    return true;
}
static bool writeExact(const void* buf, size_t len) {
    const auto* p = static_cast<const uint8_t*>(buf);
    for (ssize_t n = 0; len > 0; p += n, len -= static_cast<size_t>(n)) {
        n = ::write(STDOUT_FILENO, p, len);
        if (n <= 0) return false;
    }
    return true;
}
static bool waitForRequest(int timeoutMs) {
    struct pollfd pfd = {STDIN_FILENO, POLLIN, 0};
    return ::poll(&pfd, 1, timeoutMs) > 0 && (pfd.revents & POLLIN);
}
#endif

int main(int argc, char* argv[]) {
#ifdef __APPLE__
    pthread_set_qos_class_self_np(QOS_CLASS_USER_INITIATED, 0);
#endif

    if (argc < 2) {
        return 1;
    }
    std::string modelPath = argv[1];
    if (!std::filesystem::exists(modelPath)) {
        return 2;
    }

    LlmPredictor predictor;
    if (!predictor.loadModel(modelPath, 2)) {
        return 3;
    }

    // Warmup pass so first user pause has zero graph-init overhead
    predictor.predict("Hello, I ", "wa", 2, 0.25f);

    // 10-minute idle timeout (600,000 ms) so helper exits and returns RAM when user isn't typing
    constexpr int kIdleTimeoutMs = 10 * 60 * 1000;

    while (true) {
        if (!waitForRequest(kIdleTimeoutMs)) break; // idle for ten minutes, or the parent is gone

        RequestHeader req;
        if (!readExact(&req, sizeof(req))) {
            break;
        }
        if (req.magic != kRequestMagic || req.contextLen > kMaxContextBytes || req.partialLen > kMaxPartialBytes) {
            break;
        }

        std::string context(req.contextLen, '\0');
        std::string partial(req.partialLen, '\0');
        if (req.contextLen > 0 && !readExact(context.data(), req.contextLen)) break;
        if (req.partialLen > 0 && !readExact(partial.data(), req.partialLen)) break;

        if (req.op == kShutdown) { // Shutdown
            break;
        }

        ResponseHeader resp;
        resp.generation = req.generation;
        std::string outUTF8;

        if (req.op == kPredict) {
            PredictionResult r = predictor.predict(context, partial, std::max<int>(1, req.maxWords), 0.06f);
            resp.latencyUs = r.latencyUs;
            resp.confidence = static_cast<float>(r.confidence);
            outUTF8 = LlmPredictor::wstringToUtf8(r.text);
        }

        resp.textLen = static_cast<uint32_t>(outUTF8.size());
        if (!writeExact(&resp, sizeof(resp))) break;
        if (!outUTF8.empty() && !writeExact(outUTF8.data(), outUTF8.size())) break;
    }

    predictor.unload();
    return 0;
}
