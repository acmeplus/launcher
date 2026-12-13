#ifndef MUSIC_H
#define MUSIC_H

// Background music: the knulli track collection (/usr/share/knulli/music on
// the devices) played through SDL2_mixer. The player is deliberately lazy and
// forgiving: the audio device is only opened when music is actually enabled,
// and every failure - no audio device, no tracks, an undecodable file - just
// means no music, never a failed start. Tracks play one after another in
// shuffled order; SDL2_mixer has no end-of-track callback, so the owner polls
// update() once per frame and the next track starts when Mix_PlayingMusic()
// drops to 0 (a one-frame gap between tracks, inaudible in practice).
//
// halt()/resume() wrap the game launch: the launcher blocks in launchGame()
// while the emulator runs and must not play music over the game's audio.

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <string>
#include <vector>

#include <dirent.h>

#include <SDL2/SDL_mixer.h>

class MusicPlayer {
public:
    // LAUNCHER_MUSIC_DIR overrides the collection path (testing on machines
    // without the knulli music).
    static std::string musicDir() {
        const char* e = getenv("LAUNCHER_MUSIC_DIR");
        return (e && *e) ? std::string(e) : std::string("/usr/share/knulli/music");
    }

    bool enabled() const { return enabled_; }
    bool playing() const { return playing_; }
    int trackCount() const { return (int)tracks_.size(); }
    const std::string& title() const { return title_; }

    // The toggle: on starts (and opens the audio device), off stops. Safe to
    // call every frame; only real changes do work.
    void setEnabled(bool on) {
        if (on == enabled_) return;
        enabled_ = on;
        if (on) {
            if (!audio_ && !init()) return;
            next();
        } else {
            halt();
        }
    }

    // Called once per frame: start the first track, and the next one when the
    // current track has ended.
    void update() {
        if (!enabled_ || !audio_ || dead_) return;
        if (!playing_) { next(); return; }
        if (Mix_PlayingMusic() == 0) {
            playing_ = false;
            next();
        }
    }

    // Stop without forgetting the queue - the emulator owns the audio while a
    // game runs. resume() picks the next track when the game exits.
    void halt() {
        if (!audio_) return;
        Mix_HaltMusic();
        playing_ = false;
    }

    void resume() {
        if (!enabled_ || !audio_ || dead_) return;
        if (!playing_) next();
    }

    void shutdown() {
        halt();
        if (music_) { Mix_FreeMusic(music_); music_ = nullptr; }
        if (audio_) { Mix_CloseAudio(); audio_ = false; }
    }

private:
    bool initialised_ = false;
    bool audio_ = false;
    bool enabled_ = false;
    bool playing_ = false;
    bool dead_ = false;        // nothing playable in the collection: stop trying
    Mix_Music* music_ = nullptr;
    std::vector<std::string> tracks_;   // every file found, in directory order
    std::vector<std::string> order_;    // the shuffled play order
    size_t cursor_ = 0;
    std::string title_;

    static bool debug() {
        return getenv("LAUNCHER_DEBUG") != nullptr ||
               getenv("LAUNCHER_AUDIO_TRACE") != nullptr;
    }

    // Open the audio device and scan the collection. Idempotent; false when
    // music cannot run here.
    bool init() {
        if (initialised_) return audio_;
        initialised_ = true;
        scan(musicDir());
        if (tracks_.empty()) {
            if (debug()) std::fprintf(stderr, "music: no tracks in %s\n", musicDir().c_str());
            dead_ = true;
            return false;
        }
        // Device defaults first, then the two rates that cover the handhelds.
        const int rates[] = {0, 44100, 48000};
        for (int rate : rates) {
            if (Mix_OpenAudio(rate, MIX_DEFAULT_FORMAT, 2, 512) == 0) {
                audio_ = true;
                break;
            }
        }
        if (!audio_) {
            if (debug()) std::fprintf(stderr, "music: no audio device (%s)\n", Mix_GetError());
            return false;
        }
        if (debug())
            std::fprintf(stderr, "music: %d tracks from %s\n", (int)tracks_.size(),
                         musicDir().c_str());
        return true;
    }

    void scan(const std::string& dir) {
        tracks_.clear();
        std::string base = dir;
        while (!base.empty() && base.back() == '/') base.pop_back();
        DIR* d = opendir(base.c_str());
        if (!d) return;
        while (struct dirent* e = readdir(d)) {
            if (e->d_name[0] == '.') continue;
            std::string name = e->d_name;
            std::string ext = lower(suffix(name));
            if (ext != ".ogg" && ext != ".mp3" && ext != ".flac" && ext != ".wav")
                continue;
            tracks_.push_back(base + "/" + name);
        }
        closedir(d);
    }

    // Play the next track, skipping anything the mixer cannot load. A whole
    // pass with nothing playable marks the collection dead so a corrupt dir
    // cannot spin the frame loop.
    void next() {
        if (!audio_ || dead_ || tracks_.empty()) return;
        if (order_.empty()) shuffle();
        for (size_t pass = 0; pass < 2; ++pass) {
            while (cursor_ < order_.size()) {
                const std::string& path = order_[cursor_++];
                Mix_Music* m = Mix_LoadMUS(path.c_str());
                if (!m) {
                    if (debug()) std::fprintf(stderr, "music: cannot load %s\n", path.c_str());
                    continue;
                }
                if (Mix_PlayMusic(m, 1) != 0) {
                    if (debug()) std::fprintf(stderr, "music: cannot play %s (%s)\n",
                                              path.c_str(), Mix_GetError());
                    Mix_FreeMusic(m);
                    continue;
                }
                if (music_) Mix_FreeMusic(music_);
                music_ = m;
                playing_ = true;
                title_ = stem(path);
                if (debug()) std::fprintf(stderr, "music: playing \"%s\"\n", title_.c_str());
                return;
            }
            // Queue exhausted: reshuffle and go around once more.
            shuffle();
        }
        dead_ = true;
        if (debug()) std::fprintf(stderr, "music: no playable track in %s\n", musicDir().c_str());
    }

    void shuffle() {
        order_ = tracks_;
        std::shuffle(order_.begin(), order_.end(),
                     std::mt19937{(unsigned)std::random_device{}()});
        cursor_ = 0;
    }

    static std::string lower(std::string s) {
        for (char& c : s) c = (char)std::tolower((unsigned char)c);
        return s;
    }

    static std::string suffix(const std::string& name) {
        size_t p = name.rfind('.');
        return p == std::string::npos ? std::string() : name.substr(p);
    }

    static std::string stem(const std::string& path) {
        size_t s = path.rfind('/');
        std::string name = s == std::string::npos ? path : path.substr(s + 1);
        size_t p = name.rfind('.');
        return p == std::string::npos ? name : name.substr(0, p);
    }
};

#endif  // MUSIC_H