// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 the xenon2-recomp authors
#include "crash_log.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <atomic>
#include <csignal>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <mutex>
#include <thread>

#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <fcntl.h>
#include <io.h>
#include <sys/stat.h>
#else
#include <dlfcn.h>
#include <execinfo.h>
#include <fcntl.h>
#include <unistd.h>
#endif

namespace x2::crashlog {
namespace {

#ifdef _WIN32
int sys_open(const char* path) {
    return _open(path, _O_WRONLY | _O_CREAT | _O_TRUNC | _O_BINARY | _O_NOINHERIT, _S_IREAD | _S_IWRITE);
}
int sys_pipe(int fds[2]) {
    return _pipe(fds, 1 << 16, _O_BINARY | _O_NOINHERIT);
}
int sys_read(int fd, char* p, unsigned n) {
    return _read(fd, p, n);
}
void sys_write(int fd, const char* p, size_t n) {
    while (n > 0) {
        const int done = _write(fd, p, unsigned(n));
        if (done <= 0)
            return;
        p += done;
        n -= size_t(done);
    }
}
int sys_dup(int fd) {
    return _dup(fd);
}
int sys_dup2(int from, int to) {
    return _dup2(from, to);
}
int sys_close(int fd) {
    return _close(fd);
}
int sys_fileno(std::FILE* f) {
    return _fileno(f);
}
const char* const kNull = "NUL";
#else
int sys_open(const char* path) {
    return open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
}
int sys_pipe(int fds[2]) {
    if (pipe(fds) != 0)
        return -1;
    fcntl(fds[0], F_SETFD, FD_CLOEXEC);
    fcntl(fds[1], F_SETFD, FD_CLOEXEC);
    return 0;
}
int sys_read(int fd, char* p, unsigned n) {
    return int(read(fd, p, n));
}
void sys_write(int fd, const char* p, size_t n) {
    while (n > 0) {
        const ssize_t done = write(fd, p, n);
        if (done <= 0)
            return;
        p += done;
        n -= size_t(done);
    }
}
int sys_dup(int fd) {
    return dup(fd);
}
int sys_dup2(int from, int to) {
    return dup2(from, to);
}
int sys_close(int fd) {
    return close(fd);
}
int sys_fileno(std::FILE* f) {
    return fileno(f);
}
const char* const kNull = "/dev/null";
#endif

// The last output printed, for crash.log: a ring of the newest bytes of both streams.
constexpr size_t kTail = 16384;
char tail_[kTail];
std::atomic<size_t> tail_end_{0}; // bytes ever added
std::mutex tail_mutex_;

void remember(const char* p, size_t n) {
    std::lock_guard<std::mutex> lock(tail_mutex_);
    const size_t at = tail_end_.load(std::memory_order_relaxed);
    for (size_t i = 0; i < n; ++i)
        tail_[(at + i) % kTail] = p[i];
    tail_end_.store(at + n, std::memory_order_release);
}

// One stream copied to its log: the stream's descriptor writes into a pipe, and a thread passes what comes out to the
// file and to where the stream went before (if anywhere).
struct Tee {
    std::FILE* stream = nullptr;
    int fd = -1;       // the stream's descriptor
    int before = -1;   // where it went before, -1 if nowhere
    int file = -1;     // the log
    int pipe_out = -1; // the reading end
    std::thread thread;
};
Tee tees_[2];

bool has_target(std::FILE* stream) {
    const int fd = sys_fileno(stream);
#ifdef _WIN32
    // A Windows program started from Explorer has no standard streams.
    return fd >= 0 && _get_osfhandle(fd) != -1 && _get_osfhandle(fd) != -2;
#else
    return fd >= 0;
#endif
}

void tee(Tee& t, std::FILE* stream, const std::string& path) {
    std::fflush(stream);
    t.stream = stream;
    t.file = sys_open(path.c_str());
    if (t.file < 0)
        return;
    if (has_target(stream))
        t.before = sys_dup(sys_fileno(stream));
    else if (!std::freopen(kNull, "w", stream)) // a descriptor for the stream to write to
        return;
    t.fd = sys_fileno(stream);
    int fds[2];
    if (t.fd < 0 || sys_pipe(fds) != 0) {
        if (t.fd >= 0)
            sys_dup2(t.file, t.fd); // at least the file
        return;
    }
    sys_dup2(fds[1], t.fd);
    sys_close(fds[1]);
    t.pipe_out = fds[0];
    std::setvbuf(stream, nullptr, _IONBF, 0);
    t.thread = std::thread([&t]() {
        char buf[4096];
        for (int n; (n = sys_read(t.pipe_out, buf, sizeof buf)) > 0;) {
            if (t.before >= 0)
                sys_write(t.before, buf, size_t(n));
            sys_write(t.file, buf, size_t(n));
            remember(buf, size_t(n));
        }
    });
}

void rotate(const std::string& dir, const char* name) {
    std::error_code ec;
    const auto from = std::filesystem::u8path(dir + name + ".log");
    if (std::filesystem::exists(from, ec))
        std::filesystem::rename(from, std::filesystem::u8path(dir + name + ".previous.log"), ec);
}

void SDLCALL sdl_log(void*, int, SDL_LogPriority priority, const char* message) {
    if (priority >= SDL_LOG_PRIORITY_ERROR)
        std::fprintf(stderr, "SDL error: %s\n", message);
    else if (priority == SDL_LOG_PRIORITY_WARN)
        std::fprintf(stderr, "SDL warning: %s\n", message);
    else
        std::fprintf(stdout, "%s\n", message);
}

// ---- the crash report ----
char crash_path_[1024];
char version_[64];
char terminate_what_[512];
std::atomic<bool> reporting_{false};

#ifdef _WIN32
using Out = HANDLE;
void out_raw(Out h, const char* s, size_t n) {
    DWORD done = 0;
    WriteFile(h, s, DWORD(n), &done, nullptr);
}
#else
using Out = int;
void out_raw(Out fd, const char* s, size_t n) {
    sys_write(fd, s, n);
}
#endif

void out(Out o, const char* format, ...) {
    char line[1024];
    va_list args;
    va_start(args, format);
    const int n = std::vsnprintf(line, sizeof line, format, args);
    va_end(args);
    if (n > 0)
        out_raw(o, line, std::min(size_t(n), sizeof line - 1));
}

// Waits a moment for the copying threads to write what was printed last, then adds it to the report.
void out_tail(Out o) {
    std::fflush(stdout);
    std::fflush(stderr);
#ifdef _WIN32
    Sleep(150);
#else
    usleep(150000);
#endif
    const size_t end = tail_end_.load(std::memory_order_acquire);
    const size_t start = end > kTail ? end - kTail : 0;
    out(o, "\nThe last lines printed before it:\n");
    char chunk[512];
    size_t n = 0;
    for (size_t i = start; i < end; ++i) {
        chunk[n++] = tail_[i % kTail];
        if (n == sizeof chunk) {
            out_raw(o, chunk, n);
            n = 0;
        }
    }
    out_raw(o, chunk, n);
}

#ifdef _WIN32
// "Module.dll+0x1234" for a code address.
void where(uint64_t address, char* text, size_t size) {
    HMODULE module = nullptr;
    char path[MAX_PATH] = "?";
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCSTR>(address), &module) &&
        GetModuleFileNameA(module, path, sizeof path)) {
        const char* name = std::max(std::strrchr(path, '\\'), std::strrchr(path, '/'));
        std::snprintf(text, size, "%s+0x%llx", name ? name + 1 : path,
                      (unsigned long long)(address - reinterpret_cast<uint64_t>(module)));
    } else {
        std::snprintf(text, size, "0x%llx", (unsigned long long)address);
    }
}

const char* describe(DWORD code) {
    switch (code) {
        case EXCEPTION_ACCESS_VIOLATION:
            return "access violation";
        case EXCEPTION_STACK_OVERFLOW:
            return "stack overflow";
        case EXCEPTION_ILLEGAL_INSTRUCTION:
            return "illegal instruction";
        case EXCEPTION_INT_DIVIDE_BY_ZERO:
            return "division by zero";
        case EXCEPTION_IN_PAGE_ERROR:
            return "page could not be read";
        case 0xC0000409:
            return "the program stopped itself (fast fail)";
        case 0xE06D7363:
            return "C++ exception";
        default:
            return "fault";
    }
}

void report(const char* what, const EXCEPTION_RECORD* record, const CONTEXT* context) {
    if (reporting_.exchange(true))
        return;
    std::fprintf(stderr, "crash: %s; see crash.log\n", what);
    HANDLE h = CreateFileA(crash_path_, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL,
                           nullptr);
    if (h == INVALID_HANDLE_VALUE)
        return;
    SYSTEMTIME now;
    GetLocalTime(&now);
    out(h, "Xenon 2 Megablast: Enhanced Recomp %s stopped on a fault, %04u-%02u-%02u %02u:%02u:%02u.\n", version_,
        now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond);
    out(h, "%s\n", what);
    char at[MAX_PATH + 32];
    if (record) {
        where(reinterpret_cast<uint64_t>(record->ExceptionAddress), at, sizeof at);
        out(h, "Exception %08lX (%s) at %s.\n", record->ExceptionCode, describe(record->ExceptionCode), at);
        if ((record->ExceptionCode == EXCEPTION_ACCESS_VIOLATION || record->ExceptionCode == EXCEPTION_IN_PAGE_ERROR) &&
            record->NumberParameters >= 2) {
            const ULONG_PTR kind = record->ExceptionInformation[0];
            out(h, "It tried to %s address 0x%llx.\n", kind == 0 ? "read" : kind == 1 ? "write" : "run code at",
                (unsigned long long)record->ExceptionInformation[1]);
        }
    }
    if (terminate_what_[0])
        out(h, "Uncaught exception: %s\n", terminate_what_);
#if defined(_M_X64) || defined(__x86_64__)
    if (context) {
        out(h, "\nThe calls that led there, newest first:\n");
        CONTEXT c = *context;
        ULONG_PTR low = 0, high = 0;
        GetCurrentThreadStackLimits(&low, &high);
        for (int i = 0; i < 48 && c.Rip; ++i) {
            where(c.Rip, at, sizeof at);
            out(h, "  %s\n", at);
            DWORD64 base = 0;
            if (PRUNTIME_FUNCTION fn = RtlLookupFunctionEntry(c.Rip, &base, nullptr)) {
                PVOID data = nullptr;
                DWORD64 frame = 0;
                RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, c.Rip, fn, &c, &data, &frame, nullptr);
            } else {
                if (c.Rsp < low || c.Rsp + 8 > high)
                    break;
                c.Rip = *reinterpret_cast<const DWORD64*>(c.Rsp);
                c.Rsp += 8;
            }
            if (c.Rsp < low || c.Rsp >= high)
                break;
        }
    }
#endif
    out_tail(h);
    CloseHandle(h);
}

LONG WINAPI on_fault(EXCEPTION_POINTERS* ep) {
    char what[64];
    std::snprintf(what, sizeof what, "exception %08lX", ep->ExceptionRecord->ExceptionCode);
    report(what, ep->ExceptionRecord, ep->ContextRecord);
    return EXCEPTION_EXECUTE_HANDLER;
}

void on_abort(int) {
    CONTEXT c{};
    RtlCaptureContext(&c);
    report("the program stopped itself (abort)", nullptr, &c);
    std::signal(SIGABRT, SIG_DFL);
}
#else
const char* signal_name(int sig) {
    switch (sig) {
        case SIGSEGV:
            return "SIGSEGV, a bad memory access";
        case SIGBUS:
            return "SIGBUS, a bad memory access";
        case SIGILL:
            return "SIGILL, an illegal instruction";
        case SIGFPE:
            return "SIGFPE, an arithmetic fault";
        case SIGABRT:
            return "SIGABRT, the program stopped itself";
        default:
            return "a signal";
    }
}

void on_signal(int sig, siginfo_t* info, void*) {
    if (!reporting_.exchange(true)) {
        const int fd = open(crash_path_, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (fd >= 0) {
            out(fd, "Xenon 2 Megablast: Enhanced Recomp %s stopped on a fault.\n", version_);
            out(fd, "Signal %d (%s), address %p.\n", sig, signal_name(sig), info ? info->si_addr : nullptr);
            if (terminate_what_[0])
                out(fd, "Uncaught exception: %s\n", terminate_what_);
            void* frames[48];
            const int n = backtrace(frames, 48);
            out(fd, "\nThe calls that led there, newest first:\n");
            for (int i = 0; i < n; ++i) {
                Dl_info di{};
                if (dladdr(frames[i], &di) && di.dli_fname) {
                    const char* name = std::strrchr(di.dli_fname, '/');
                    out(fd, "  %s+0x%lx\n", name ? name + 1 : di.dli_fname,
                        (unsigned long)(static_cast<char*>(frames[i]) - static_cast<char*>(di.dli_fbase)));
                } else {
                    out(fd, "  %p\n", frames[i]);
                }
            }
            out_tail(fd);
            close(fd);
        }
    }
    signal(sig, SIG_DFL);
    raise(sig);
}
#endif

void on_terminate() {
    try {
        if (const auto e = std::current_exception())
            std::rethrow_exception(e);
    } catch (const std::exception& e) {
        std::snprintf(terminate_what_, sizeof terminate_what_, "%s", e.what());
    } catch (...) {
        std::snprintf(terminate_what_, sizeof terminate_what_, "(not a standard exception)");
    }
    std::abort();
}

bool started_ = false;

} // namespace

void start(const std::string& dir, const char* version) {
    if (started_)
        return;
    started_ = true;
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::u8path(dir), ec);
    for (const char* name : {"session", "errors", "crash"})
        rotate(dir, name);
    std::snprintf(crash_path_, sizeof crash_path_, "%scrash.log", dir.c_str());
    std::snprintf(version_, sizeof version_, "%s", version);
    tee(tees_[0], stdout, dir + "session.log");
    tee(tees_[1], stderr, dir + "errors.log");
    std::atexit(finish);

    SDL_SetLogOutputFunction(sdl_log, nullptr);
    for (const int category : {SDL_LOG_CATEGORY_GPU, SDL_LOG_CATEGORY_RENDER, SDL_LOG_CATEGORY_VIDEO,
                               SDL_LOG_CATEGORY_AUDIO, SDL_LOG_CATEGORY_SYSTEM})
        SDL_SetLogPriority(category, SDL_LOG_PRIORITY_WARN);

    std::set_terminate(on_terminate);
#ifdef _WIN32
    ULONG guarantee = 64 * 1024; // room for the report after a stack overflow
    SetThreadStackGuarantee(&guarantee);
    SetUnhandledExceptionFilter(on_fault);
    std::signal(SIGABRT, on_abort);
#else
    static char alternate[64 * 1024];
    stack_t st{};
    st.ss_sp = alternate;
    st.ss_size = sizeof alternate;
    sigaltstack(&st, nullptr);
    struct sigaction sa {};
    sa.sa_sigaction = on_signal;
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigemptyset(&sa.sa_mask);
    for (const int sig : {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT})
        sigaction(sig, &sa, nullptr);
#endif
}

void finish() {
    if (!started_)
        return;
    started_ = false;
    for (Tee& t : tees_) {
        if (!t.stream)
            continue;
        std::fflush(t.stream);
        if (t.pipe_out >= 0) {
            // The stream back to where it went (or nowhere): the pipe's writing end closes, and the thread ends once
            // it has written the rest.
            const int back = t.before >= 0 ? t.before : sys_open(kNull);
            if (back >= 0)
                sys_dup2(back, t.fd);
            if (t.thread.joinable())
                t.thread.join();
            sys_close(t.pipe_out);
            if (back >= 0 && back != t.before)
                sys_close(back);
        }
        if (t.before >= 0)
            sys_close(t.before);
        if (t.file >= 0)
            sys_close(t.file);
        t = {};
    }
}

} // namespace x2::crashlog
