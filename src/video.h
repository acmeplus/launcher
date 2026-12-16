#ifndef VIDEO_H
#define VIDEO_H

// video.h - video previews: the focused cover-flow card plays its rom's clip
// (<system>/videos/<stem>-video.mp4, the KNULLI convention) in place of the
// still cover. Everything else - discovery, when to start and stop - lives in
// main.cpp; this module owns the playback mechanics only.
//
// Design (the "ffmpeg subprocess" option):
//   - The device ships an ffmpeg binary and the launcher links no media
//     library at all: playback is an ffmpeg child process piping raw BGRA
//     frames to us. A decoder crash, a missing binary or an unreadable clip
//     can never take the launcher down - it just means the cover stays still.
//   - ffmpeg does the scaling before the pipe (scale+pad to the card's box,
//     letterboxed), so a frame is boxW*boxH*4 bytes (~0.5 MB at 405x300) and
//     the pipe never carries full-resolution pixels. -re paces the read at
//     the clip's native frame rate (without it ffmpeg decodes flat out and
//     the surplus is just dropped - measured ~8 cores on the dev box for a
//     360p clip), -threads caps the decoder so the renderer keeps cores, and
//     -an skips audio decoding: the launcher's own music owns the sound,
//     previews are silent.
//   - One pump thread owns the pipe and the child's whole lifecycle: it
//     blocks on read() (never the main loop), assembles frames and publishes
//     the newest one into a double buffer; older frames are dropped, so the
//     preview shows "now", never a growing queue. The main loop's tick()
//     uploads at most one frame per frame and at most ~30 per second, so a
//     busy renderer simply shows fewer frames instead of falling behind.
//   - Looping is a re-spawn at EOF, not ffmpeg's -stream_loop: that option
//     combined with -re stalled the demuxer at the loop boundary (observed
//     on ffmpeg 9; the device runs 8.1, and betting preview behaviour on
//     version-specific demuxer quirks is not worth a re-spawn's ~50 ms once
//     per clip length). A re-spawn only happens after a pass that produced
//     frames, so a broken clip or a missing binary fails once and leaves the
//     cover up - never a hot loop.
//   - Focus change, menu open or a pending launch stop the child and join
//     the pump; halt() brackets launchGame(), which blocks the whole loop
//     while a game runs.
//
// Compile option: the whole module is gated behind LAUNCHER_VIDEO (Makefile
// VIDEO=1/0, default 1). With VIDEO=0 a null object is compiled instead and
// every call is a no-op - the integration code in main.cpp is identical
// either way, and the launcher behaves exactly as it did without previews.
// At runtime the module degrades on its own too: no ffmpeg binary, no clip,
// broken clip -> the static cover, logged under LAUNCHER_DEBUG.

#include <atomic>
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include <SDL2/SDL.h>

#ifdef LAUNCHER_VIDEO

class VideoPreview {
public:
    // Start playing `path` (looped by re-spawn) scaled into the card box.
    // `rom` is the title label the UI matches against when it decides whether
    // to draw the video texture. Returns false only when the child could not
    // be started at all (no fork/pipe); a clip that dies right after spawning
    // is reported through dead() once the pump thread notices.
    bool begin(const std::string& path, const std::string& rom, SDL_Renderer* ren,
               int boxW, int boxH, int threads);

    // Stop the child and join the pump. Safe at any time, any number of
    // times, from any state.
    void stop();

    // Per frame (main thread): upload the newest frame when one arrived and
    // the rate limit allows.
    void tick(SDL_Renderer* ren);

    bool playing() const { return pid_.load() > 0 && !dead_.load(std::memory_order_acquire); }
    // The child ended by itself (clip broken, unsupported codec, no ffmpeg
    // binary): the UI keeps showing the cover and the owner gives up on this
    // title until the focus moves.
    bool dead() const { return dead_.load(std::memory_order_acquire); }
    // The frame texture once at least one frame was uploaded, else nullptr
    // (the UI falls back to the static cover until then). Owned by the module.
    SDL_Texture* texture() const { return uploaded_ ? tex_ : nullptr; }
    const std::string& rom() const { return rom_; }

    // Bracket a blocking launchGame(): no decoder should be alive (and none
    // should be spawned) while the emulator owns the machine. The display
    // handoff destroys the launcher's renderer right after this call, and the
    // frame texture belongs to it - drop it here so the next begin() cannot
    // destroy a dangling pointer.
    void halt() {
        stop();
        if (tex_) { SDL_DestroyTexture(tex_); tex_ = nullptr; }
        texRen_ = nullptr;
        uploaded_ = false;
    }

    static constexpr bool kCompiledIn = true;

private:
    // fork+exec the ffmpeg child into pipeFd_; the pump (and begin()) own
    // the result. Called with m_ held when looping, so a concurrent stop()
    // can never kill a pid that was just reaped (or a recycled one).
    bool spawnChild();

    std::atomic<int> pid_{-1};
    int pipeFd_ = -1;                  // pump-private after begin(); closed by stop() after join
    std::string rom_;
    std::string path_;
    int boxW_ = 0, boxH_ = 0;
    int threads_ = 2;
    size_t frameBytes_ = 0;

    std::thread pump_;
    std::atomic_bool dead_{false};
    std::atomic_bool reaped_{false};   // pump already waitpid'd the child
    std::atomic_bool stopping_{false}; // stop() in progress: EOF is expected, not a clip end
    std::atomic_uint64_t seq_{0};      // bumped per published frame
    uint64_t lastSeq_ = 0;             // main thread: last uploaded frame

    // Double buffer. The pump assembles into its thread-local buffer and
    // publishes it by swapping it with front_ under m_; the main thread only
    // ever reads front_, under the same lock. The buffer given back by the
    // swap is reused as the next assembly target - no allocation per frame,
    // and no frame is ever copied twice.
    std::mutex m_;
    std::vector<char> front_;

    SDL_Renderer* texRen_ = nullptr;
    SDL_Texture* tex_ = nullptr;
    bool uploaded_ = false;
    Uint64 lastUpload_ = 0;
    Uint64 uploadInterval_ = 0;        // ~1/30 s in performance-counter ticks
};

// ------------------------------------------------------------------ impl

inline bool VideoPreview::spawnChild() {
    int pfd[2];
    if (pipe(pfd) != 0) return false;
    pid_t pid = fork();
    if (pid < 0) {
        close(pfd[0]);
        close(pfd[1]);
        return false;
    }
    if (pid == 0) {
        // Child: stdout becomes the pipe, then exec. fork+exec only - no
        // launcher state is touched, and exec replaces everything anyway.
        close(pfd[0]);
        if (dup2(pfd[1], STDOUT_FILENO) < 0) _exit(127);
        if (pfd[1] > STDOUT_FILENO) close(pfd[1]);
        char vf[256];
        std::snprintf(vf, sizeof(vf),
                      "scale=%d:%d:force_original_aspect_ratio=decrease:"
                      "flags=fast_bilinear,pad=%d:%d:(ow-iw)/2:(oh-ih)/2:color=black",
                      boxW_, boxH_, boxW_, boxH_);
        std::string th = std::to_string(threads_);
        char* argv[] = {
            (char*)"ffmpeg",   (char*)"-v",        (char*)"quiet",
            (char*)"-nostdin", (char*)"-hide_banner",
            // -re paces the read at the clip's native frame rate: without it
            // ffmpeg decodes as fast as the machine allows and the pump just
            // drops the surplus (measured: ~8 cores on the dev box for a
            // 360p clip). With it, decode stays a fraction of one core.
            (char*)"-re",
            (char*)"-threads", (char*)th.c_str(),
            (char*)"-i",       (char*)path_.c_str(),
            (char*)"-vf",      vf,
            (char*)"-an",      (char*)"-sn",
            (char*)"-f",       (char*)"rawvideo",
            (char*)"-pix_fmt", (char*)"bgra",
            (char*)"pipe:1",   nullptr};
        execvp("ffmpeg", argv);
        _exit(127);   // no ffmpeg binary (or not executable): reported as dead
    }
    // Parent: the write end belongs to the child; keep only the read end.
    close(pfd[1]);
    if (pipeFd_ >= 0) close(pipeFd_);   // looping: the old pipe is done
    pipeFd_ = pfd[0];
    pid_.store(pid);
    return true;
}

inline bool VideoPreview::begin(const std::string& path, const std::string& rom,
                                SDL_Renderer* ren, int boxW, int boxH, int threads) {
    stop();
    if (path.empty() || boxW <= 0 || boxH <= 0 || ren == nullptr) return false;
    threads_ = threads < 1 ? 1 : (threads > 4 ? 4 : threads);

    rom_ = rom;
    path_ = path;
    boxW_ = boxW;
    boxH_ = boxH;
    frameBytes_ = (size_t)boxW_ * (size_t)boxH_ * 4;
    dead_.store(false);
    reaped_.store(false);
    stopping_.store(false);
    lastSeq_ = 0;
    seq_.store(0);
    uploaded_ = false;
    lastUpload_ = 0;
    if (uploadInterval_ == 0)
        uploadInterval_ = SDL_GetPerformanceFrequency() / 30;

    // Texture: created here, uploaded by tick(). BGRA bytes in memory read
    // as 0xAARRGGBB on the little-endian targets the launcher builds for.
    texRen_ = ren;
    if (tex_) SDL_DestroyTexture(tex_);
    tex_ = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888,
                             SDL_TEXTUREACCESS_STREAMING, boxW_, boxH_);
    if (!tex_) return false;
    // Blend, like the baked shadow/reflection textures: with the default
    // (none) the geometry pass writes opaque and the reflection's per-vertex
    // alpha fade would be discarded by the renderer.
    SDL_SetTextureBlendMode(tex_, SDL_BLENDMODE_BLEND);

    front_.assign(frameBytes_, 0);

    if (!spawnChild()) {
        SDL_DestroyTexture(tex_);
        tex_ = nullptr;
        return false;
    }

    if (getenv("LAUNCHER_DEBUG"))
        std::fprintf(stderr, "video: play %s -> %dx%d box, %d threads (pipe fd %d, pid %d)\n",
                     path_.c_str(), boxW_, boxH_, threads_, pipeFd_, pid_.load());

    // The pump: owns the pipe and the child. Blocking reads (its own thread -
    // the main loop never waits), whole frames only, newest wins; at EOF a
    // productive pass re-spawns the clip (the loop), an empty one gives up.
    pump_ = std::thread([this]() {
        std::vector<char> asmBuf(frameBytes_);
        bool passProduced = false;
        bool firstFrame = true;
        int errNo = 0;
        while (!stopping_.load(std::memory_order_acquire)) {
            bool eof = false, err = false;
            while (!stopping_.load(std::memory_order_acquire)) {
                char* p = asmBuf.data();
                size_t left = frameBytes_;
                while (left > 0) {
                    ssize_t n = ::read(pipeFd_, p, left);
                    if (n > 0) {
                        p += n;
                        left -= (size_t)n;
                        continue;
                    }
                    if (n == 0) { eof = true; break; }     // child gone
                    if (errno == EINTR) continue;          // signal: retry
                    err = true;
                    errNo = errno;
                    break;
                }
                if (eof || err) break;
                if (left == 0) {                           // whole frame
                    if (firstFrame && getenv("LAUNCHER_DEBUG")) {
                        firstFrame = false;
                        std::fprintf(stderr, "video: first frame received (fd %d)\n", pipeFd_);
                    }
                    {
                        std::lock_guard<std::mutex> lk(m_);
                        std::swap(front_, asmBuf);
                    }
                    seq_.fetch_add(1, std::memory_order_release);
                    passProduced = true;
                }
            }
            if (err) {
                if (getenv("LAUNCHER_DEBUG"))
                    std::fprintf(stderr, "video: read error on fd %d (errno %d: %s)\n",
                                 pipeFd_, errNo, std::strerror(errNo));
                break;
            }
            if (stopping_.load(std::memory_order_acquire)) break;
            if (!eof) break;                               // shouldn't happen; be safe
            // EOF: the clip ended. Loop it by re-spawning - but only after a
            // pass that produced frames, so a broken clip or a missing binary
            // fails once instead of hot-looping.
            if (!passProduced) {
                if (getenv("LAUNCHER_DEBUG"))
                    std::fprintf(stderr, "video: EOF with no frames, giving up (fd %d)\n",
                                 pipeFd_);
                break;
            }
            std::lock_guard<std::mutex> lk(m_);
            if (stopping_.load(std::memory_order_acquire)) break;
            int st = 0;
            // The child is at EOF but may still be tearing down. Never block
            // here while holding m_ (stop() waits on that lock): force-exit
            // it if it has not reaped itself yet.
            if (waitpid(pid_.load(), &st, WNOHANG) == 0) {
                ::kill(pid_.load(), SIGKILL);
                waitpid(pid_.load(), &st, 0);
            }
            reaped_.store(true);
            pid_.store(-1);
            if (!spawnChild()) {
                dead_.store(true);
                reaped_.store(true);
                break;
            }
            reaped_.store(false);   // the NEW child is alive and unreaped:
                                    // a concurrent stop() must kill it
            if (getenv("LAUNCHER_DEBUG"))
                std::fprintf(stderr, "video: clip looped (new pid %d): %s\n",
                             pid_.load(), path_.c_str());
            passProduced = false;
        }
        // Exit: make sure no child is left behind. stop() kills to unblock
        // the read and lets this section reap; a natural give-up reaps here.
        // Never block on a live child: force-exit it if it will not die.
        pid_t p = pid_.load();
        if (p > 0) {
            int st = 0;
            if (waitpid(p, &st, WNOHANG) == 0) {
                ::kill(p, SIGKILL);
                waitpid(p, &st, 0);
            }
            reaped_.store(true);
            pid_.store(-1);
        }
        dead_.store(true);
        if (getenv("LAUNCHER_DEBUG") && !stopping_.load())
            std::fprintf(stderr, "video: playback ended: %s\n", path_.c_str());
    });
    return true;
}

inline void VideoPreview::stop() {
    stopping_.store(true);
    // Only log stops that actually stop something: the owner calls stop()
    // every frame while no clip may run, and that would flood the log.
    if (getenv("LAUNCHER_DEBUG") && (pid_.load() > 0 || pump_.joinable()))
        std::fprintf(stderr, "video: stop (pid %d)\n", pid_.load());
    if (pump_.joinable()) {
        // Kill the child so the pump's blocking read() returns at once; the
        // decision happens under m_ because the pump's loop re-spawn holds
        // the same lock - it can never kill a pid that was just reaped, or a
        // recycled one. The pump reaps what it kills (or what died on its
        // own) before it exits, so join() leaves no zombie.
        std::lock_guard<std::mutex> lk(m_);
        if (pid_.load() > 0 && !reaped_.load()) ::kill(pid_.load(), SIGKILL);
        pump_.join();
    }
    if (pipeFd_ >= 0) {
        close(pipeFd_);
        pipeFd_ = -1;
    }
    pid_.store(-1);
    uploaded_ = false;
    lastSeq_ = 0;
    dead_.store(false);
    reaped_.store(false);
    rom_.clear();
    path_.clear();
}

inline void VideoPreview::tick(SDL_Renderer* ren) {
    if (pid_.load() < 0 || dead_.load(std::memory_order_acquire)) return;
    const uint64_t s = seq_.load(std::memory_order_acquire);
    if (s == lastSeq_) return;
    // Rate limit: at most ~30 uploads per second. A skipped frame is simply
    // superseded by the next one (latest wins); seq is not consumed.
    const Uint64 now = SDL_GetPerformanceCounter();
    if (uploaded_ && now - lastUpload_ < uploadInterval_) return;
    {
        std::lock_guard<std::mutex> lk(m_);
        if (tex_ && !front_.empty())
            SDL_UpdateTexture(tex_, nullptr, front_.data(), boxW_ * 4);
    }
    lastSeq_ = s;
    lastUpload_ = now;
    if (!uploaded_ && getenv("LAUNCHER_DEBUG"))
        std::fprintf(stderr, "video: first frame uploaded to texture\n");
    uploaded_ = true;
    (void)ren;
}

#else  // !LAUNCHER_VIDEO - null object: same API, no behaviour, no cost

class VideoPreview {
public:
    bool begin(const std::string&, const std::string&, SDL_Renderer*, int, int, int) {
        return false;
    }
    void stop() {}
    void tick(SDL_Renderer*) {}
    bool playing() const { return false; }
    bool dead() const { return false; }
    SDL_Texture* texture() const { return nullptr; }
    const std::string& rom() const { return rom_; }
    void halt() {}
    static constexpr bool kCompiledIn = false;

private:
    std::string rom_;
};

#endif  // LAUNCHER_VIDEO

#endif  // VIDEO_H