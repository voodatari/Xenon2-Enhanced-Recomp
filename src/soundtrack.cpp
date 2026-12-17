// SPDX-License-Identifier: GPL-3.0-or-later
#include "soundtrack.h"

#include "minimp3_ex.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>

namespace x2::audio {
namespace {

namespace fs = std::filesystem;
constexpr uint64_t kCueRate = 44100;

struct Line {
    std::string file, origin;
    uint64_t start = 0, entry = 0, back = 0;
    double gain = 1; // linear
};

// The names the two files had up to 0.4.0; a cue or a folder that still uses them keeps working.
std::string other_name(const std::string& file) {
    static const char* const kNames[][2] = {{"01-Megablast.mp3", "ost.mp3"}, {"02-Remix.mp3", "ost2.mp3"}};
    for (const auto& n : kNames)
        for (int i = 0; i < 2; ++i)
            if (file == n[i])
                return n[1 - i];
    return {};
}

std::string trim(std::string s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back())))
        s.pop_back();
    size_t i = 0;
    while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i])))
        ++i;
    return s.substr(i);
}

bool known_screen(const std::string& s) {
    if (s == "intro" || s == "title" || s == "level" || s == "shop")
        return true;
    const bool numbered = (s.size() == 6 && s.starts_with("level")) || (s.size() == 5 && s.starts_with("boss"));
    return numbered && s.back() >= '1' && s.back() <= '5';
}

bool number(const std::string& s, uint64_t& out) {
    if (s.empty() || s.size() > 12 || s.find_first_not_of("0123456789") != std::string::npos)
        return false;
    out = std::strtoull(s.c_str(), nullptr, 10);
    return true;
}

void read_cues(const fs::path& path, std::map<std::string, Line>& out, std::vector<std::string>& lines) {
    std::ifstream in(path);
    std::string text;
    for (unsigned n = 1; std::getline(in, text); ++n) {
        if (n == 1 && text.starts_with("\xEF\xBB\xBF"))
            text.erase(0, 3);
        text = trim(text.substr(0, text.find('#')));
        if (text.empty())
            continue;
        std::vector<std::string> f;
        std::istringstream csv(text);
        for (std::string field; std::getline(csv, field, ',');)
            f.push_back(trim(field));
        Line l;
        bool ok = f.size() >= 5 && f.size() <= 6 && known_screen(f[0]) && !f[1].empty() && number(f[2], l.start) &&
                  number(f[3], l.entry) && number(f[4], l.back);
        if (ok && f.size() == 6) {
            char* end = nullptr;
            const double v = std::strtod(f[5].c_str(), &end);
            const bool read = end && end != f[5].c_str();
            if (read && std::string(end) == "%") {
                ok = v >= 0 && v <= 400;
                l.gain = v / 100;
            } else {
                ok = read && !*end && v >= -60 && v <= 24; // dB
                l.gain = std::pow(10.0, v / 20.0);
            }
        }
        if (ok && l.entry && (l.start >= l.entry || l.back >= l.entry))
            ok = false;
        if (!ok) {
            lines.push_back(
                path.string() + ":" + std::to_string(n) +
                ": line not understood (screen, filename, startsample, loopentrysample, loopreturnsample[, volume%])");
            continue;
        }
        l.file = f[1];
        l.origin = path.string();
        out[f[0]] = std::move(l);
    }
}

bool load_mp3(const std::string& path, std::vector<int16_t>& pcm, int& channels, int& rate, std::string& error) {
    std::ifstream in(fs::path(path), std::ios::binary);
    if (!in) {
        error = "cannot read " + path;
        return false;
    }
    const std::string data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    mp3dec_t dec;
    mp3dec_file_info_t info{};
    const int r =
        mp3dec_load_buf(&dec, reinterpret_cast<const uint8_t*>(data.data()), data.size(), &info, nullptr, nullptr);
    if (r || !info.buffer || !info.samples || info.channels < 1) {
        std::free(info.buffer);
        error = path + ": not an MP3 the decoder can read";
        return false;
    }
    pcm.assign(info.buffer, info.buffer + info.samples);
    std::free(info.buffer);
    channels = info.channels;
    rate = info.hz;
    return true;
}

// A 16-bit PCM WAV as written by import_soundtrack().
bool load_wav(const std::string& path, std::vector<int16_t>& pcm, int& channels, int& rate, std::string& error) {
    std::ifstream in(fs::path(path), std::ios::binary);
    const std::string s((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    auto u = [&](size_t at, int bytes) {
        uint32_t v = 0;
        for (int i = 0; i < bytes; ++i)
            v |= uint32_t(uint8_t(s[at + size_t(i)])) << (8 * i);
        return v;
    };
    if (!in || s.size() < 44 || s.compare(0, 4, "RIFF") || s.compare(8, 8, "WAVEfmt ") || s.compare(36, 4, "data") ||
        u(34, 2) != 16 || !u(22, 2)) {
        error = path + ": not a 16-bit WAV this program wrote";
        return false;
    }
    channels = int(u(22, 2));
    rate = int(u(24, 4));
    pcm.resize(std::min<size_t>(u(40, 4), s.size() - 44) / 2);
    std::memcpy(pcm.data(), s.data() + 44, pcm.size() * 2);
    return true;
}

bool decode(const std::string& path, std::vector<int16_t>& pcm, int& channels, int& rate, std::string& error) {
    return path.ends_with(".wav") ? load_wav(path, pcm, channels, rate, error)
                                  : load_mp3(path, pcm, channels, rate, error);
}

// ---- recognising the soundtrack (music/ost.ref: two 10 ms energy envelopes of the recording the points were chosen
// on) ----
constexpr int kEnvHz = 100;

struct Reference {
    int rate = 0;
    uint64_t frames = 0, loop_point = 0, loop_start = 0; // the level loop, in its samples
    std::vector<uint8_t> env;
};

bool load_reference(const std::string& path, Reference& ref) {
    std::ifstream in(fs::path(path), std::ios::binary);
    const std::string s((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    size_t at = 8;
    auto get = [&](int bytes) {
        uint64_t v = 0;
        if (at + size_t(bytes) > s.size()) {
            at = s.size() + 1;
            return v;
        }
        for (int i = 0; i < bytes; ++i)
            v |= uint64_t(uint8_t(s[at + size_t(i)])) << (8 * i);
        at += size_t(bytes);
        return v;
    };
    if (s.size() < 8 || s.compare(0, 8, "X2OSTREF") || get(4) != 1)
        return false;
    ref.rate = int(get(4));
    ref.frames = get(8);
    at += 25; // the intro's cue
    get(1);
    get(8);
    ref.loop_point = get(8);
    ref.loop_start = get(8);
    const uint64_t n = get(4);
    if (at + n != s.size() || ref.rate < 8000)
        return false;
    ref.env.assign(s.begin() + std::ptrdiff_t(at), s.end());
    return true;
}

// The envelope as z-scored floats, two per frame (level, and level of the first difference, in half dB).
std::vector<float> zscore(std::vector<float> z) {
    for (size_t f = 0; f < 2; ++f) {
        double sum = 0, sq = 0;
        size_t n = 0;
        for (size_t i = f; i < z.size(); i += 2, ++n)
            sum += z[i];
        const double mean = n ? sum / double(n) : 0;
        for (size_t i = f; i < z.size(); i += 2)
            sq += (z[i] - mean) * (z[i] - mean);
        const double sd = n ? std::sqrt(sq / double(n)) + 1e-6 : 1;
        for (size_t i = f; i < z.size(); i += 2)
            z[i] = float((z[i] - mean) / sd);
    }
    return z;
}

std::vector<float> envelope(const std::vector<int16_t>& pcm, int channels, int rate) {
    const uint64_t frames = pcm.size() / size_t(channels) * kEnvHz / uint64_t(rate);
    std::vector<float> env;
    env.reserve(size_t(frames) * 2);
    float prev = 0;
    auto half_db = [](double energy, double len) {
        return float(std::clamp(int(std::lround(10.0 * std::log10(energy / len + 1.0) * 2.0)), 0, 255));
    };
    for (uint64_t k = 0; k < frames; ++k) {
        const uint64_t a = k * uint64_t(rate) / kEnvHz, b = (k + 1) * uint64_t(rate) / kEnvHz;
        double e1 = 0, e2 = 0;
        for (uint64_t i = a; i < b; ++i) {
            const int16_t* s = &pcm[size_t(i) * size_t(channels)];
            const float m = channels > 1 ? 0.5f * (float(s[0]) + float(s[1])) : float(s[0]);
            const float d = m - prev;
            prev = m;
            e1 += double(m) * m;
            e2 += double(d) * d;
        }
        env.push_back(half_db(e1, double(b - a)));
        env.push_back(half_db(e2, double(b - a)));
    }
    return env;
}

// Correlation of reference frames [r0, r1) with the recording shifted by `lag`; -2 when they share too little.
double correlation(const std::vector<float>& r, const std::vector<float>& u, long long lag, long long r0, long long r1,
                   long long min_frames) {
    r0 = std::max({r0, 0LL, -lag});
    r1 = std::min({r1, static_cast<long long>(r.size() / 2), static_cast<long long>(u.size() / 2) - lag});
    if (r1 - r0 < min_frames)
        return -2.0;
    double sab = 0, saa = 0, sbb = 0;
    for (long long k = r0; k < r1; ++k)
        for (int f = 0; f < 2; ++f) {
            const double a = r[size_t(k * 2 + f)], b = u[size_t((k + lag) * 2 + f)];
            sab += a * b;
            saa += a * a;
            sbb += b * b;
        }
    return sab / std::sqrt(saa * sbb + 1e-9);
}

// Where the reference's recording lies in this one (recording time = reference time + shift, in seconds). False when it
// is not the same recording all through.
bool align(const Reference& ref, const std::vector<int16_t>& pcm, int channels, int rate, double& shift, int& match) {
    const std::vector<float> r = zscore({ref.env.begin(), ref.env.end()}), u = zscore(envelope(pcm, channels, rate));
    const long long nr = static_cast<long long>(r.size() / 2);
    const long long window = std::min(nr, 60LL * kEnvHz), max_lag = 30LL * kEnvHz; // the first minute, 30 s either way
    std::vector<double> c(size_t(2 * max_lag + 1), -2.0);
    double best = -2;
    long long lag = 0;
    for (long long l = -max_lag; l <= max_lag; ++l) {
        const double v = correlation(r, u, l, 0, window, 20LL * kEnvHz);
        c[size_t(l + max_lag)] = v;
        if (v > best) {
            best = v;
            lag = l;
        }
    }
    if (best < 0.75)
        return false;
    double frac = 0; // between envelope frames: the peak of the parabola through the best one and its neighbours
    if (lag > -max_lag && lag < max_lag) {
        const double y0 = c[size_t(lag - 1 + max_lag)], y2 = c[size_t(lag + 1 + max_lag)], den = y0 - 2 * best + y2;
        if (y0 > -2 && y2 > -2 && den < -1e-9)
            frac = std::clamp(0.5 * (y0 - y2) / den, -0.5, 0.5);
    }
    // The looped part in particular (not another edit or mix of the tune).
    const long long from = static_cast<long long>(ref.loop_start * kEnvHz / uint64_t(ref.rate));
    const long long to =
        static_cast<long long>((ref.loop_point ? ref.loop_point : ref.frames) * kEnvHz / uint64_t(ref.rate));
    const double whole = correlation(r, u, lag, 0, nr, 60LL * kEnvHz);
    if (whole < 0.7 || correlation(r, u, lag, from, from + 20LL * kEnvHz, 10LL * kEnvHz) < 0.7 ||
        correlation(r, u, lag, to - 20LL * kEnvHz, to, 10LL * kEnvHz) < 0.7)
        return false;
    shift = (double(lag) + frac) / double(kEnvHz);
    match = int(std::lround(whole * 100));
    return true;
}

} // namespace

MusicChoice Soundtrack::choose(const std::vector<std::string>& names) const {
    for (const std::string& name : names)
        if (const auto it = tracks.find(name); it != tracks.end())
            return {MusicChoice::Track, it->second, name};
    return {};
}

std::vector<std::string> disk_slot_names(int slot) {
    if (slot <= 0)
        return {"title"};
    return {"level" + std::to_string(slot), "level"};
}

std::vector<std::string> cdtv_slot_names(CdtvRole role, int level, int track) {
    std::vector<std::string> names;
    if (track >= 2 && track <= 13)
        names.push_back("cd" + std::to_string(track));
    if (role == CdtvRole::Title)
        names.push_back("title");
    else if (role == CdtvRole::Level) {
        if (level >= 1 && level <= 5)
            names.push_back("level" + std::to_string(level));
        names.push_back("level");
    }
    return names;
}

std::shared_ptr<const Soundtrack> load_soundtrack(const std::vector<std::string>& dirs,
                                                  std::vector<std::string>& lines) {
    std::map<std::string, Line> cues;
    std::error_code ec;
    for (const std::string& d : dirs)
        if (!d.empty() && fs::is_regular_file(fs::path(d) / "ost.txt", ec))
            read_cues(fs::path(d) / "ost.txt", cues, lines);

    struct Decoded {
        FrameBuffer frames; // interleaved stereo
        int rate = 0;
    };
    std::map<std::string, Decoded> files;
    auto out = std::make_shared<Soundtrack>();
    for (const auto& [screen, cue] : cues) {
        std::string path;
        for (auto d = dirs.rbegin(); d != dirs.rend() && path.empty(); ++d) {
            if (d->empty())
                continue;
            for (const std::string& name : {cue.file, other_name(cue.file)}) {
                if (name.empty() || !path.empty())
                    continue;
                const fs::path file = fs::path(*d) / name;
                fs::path lined_up = file;
                lined_up.replace_extension(".wav"); // written by import_soundtrack()
                if (fs::is_regular_file(lined_up, ec))
                    path = lined_up.string();
                else if (fs::is_regular_file(file, ec))
                    path = file.string();
            }
        }
        if (path.empty()) {
            lines.push_back("soundtrack: " + screen + ": " + cue.file + " is not in any music folder");
            continue;
        }
        auto it = files.find(path);
        if (it == files.end()) {
            std::vector<int16_t> pcm;
            int channels = 0, rate = 0;
            std::string error;
            if (!decode(path, pcm, channels, rate, error)) {
                lines.push_back("soundtrack: " + error);
                continue;
            }
            const size_t n = pcm.size() / size_t(channels);
            auto stereo = std::make_shared<std::vector<float>>(n * 2);
            for (size_t i = 0; i < n; ++i) {
                (*stereo)[2 * i] = float(pcm[i * size_t(channels)]);
                (*stereo)[2 * i + 1] = float(pcm[i * size_t(channels) + (channels > 1 ? 1 : 0)]);
            }
            it = files.emplace(path, Decoded{stereo, rate}).first;
        }
        const Decoded& file = it->second;
        const uint64_t total = file.frames->size() / 2;
        auto native = [&](uint64_t cue_sample) { return (cue_sample * uint64_t(file.rate) + kCueRate / 2) / kCueRate; };
        const uint64_t start = native(cue.start), back = native(cue.back);
        uint64_t end = cue.entry ? native(cue.entry) : total;
        if (end > total) {
            lines.push_back("soundtrack: " + screen + ": the loop entry is past the end of " + cue.file +
                            "; using the end of the file");
            end = total;
        }
        if (start >= end || back >= end) {
            lines.push_back("soundtrack: " + screen + ": the points do not fit in " + cue.file);
            continue;
        }
        auto spec = std::make_shared<StreamSpec>();
        const FrameBuffer frames = file.frames;
        spec->open = [frames] { return std::make_unique<BufferStream>(frames); };
        spec->rate = file.rate;
        spec->start = start;
        spec->crossfade_ms = 0;
        spec->gain = cue.gain;
        spec->name = screen + " " + cue.file;
        // Every screen loops, the intro too: it waits for the fire button, and on the Amiga the tune never stops.
        spec->loop = LoopRule::Seamless;
        spec->loop_start = back;
        spec->loop_end = end;
        spec->frames = end;
        out->tracks[screen] = std::move(spec);
        lines.push_back("soundtrack: " + screen + " = " + path + " from " + std::to_string(cue.start) + ", at " +
                        std::to_string(cue.entry) + " back to " + std::to_string(cue.back) + ", volume " +
                        std::to_string(int(std::lround(cue.gain * 100))) + "% (" + cue.origin + ")");
    }
    if (out->tracks.empty())
        return nullptr;
    return out;
}

bool import_soundtrack(const std::string& src, const std::string& ref_path, const std::string& dest_dir,
                       std::string& msg) {
    Reference ref;
    if (!load_reference(ref_path, ref)) {
        msg = "no soundtrack reference (music/ost.ref) to check the file against";
        return false;
    }
    std::vector<int16_t> pcm;
    int channels = 0, rate = 0;
    if (!load_mp3(src, pcm, channels, rate, msg))
        return false;
    double shift = 0;
    int match = 0;
    const std::string name = fs::path(src).filename().string();
    if (rate < 8000 || !align(ref, pcm, channels, rate, shift, match)) {
        msg = name + ": it is not the recording the music points were chosen on";
        return false;
    }
    std::error_code ec;
    fs::create_directories(fs::path(dest_dir), ec);
    const fs::path mp3 = fs::path(dest_dir) / "01-Megablast.mp3", wav = fs::path(dest_dir) / "01-Megablast.wav";
    char percent[64];
    std::snprintf(percent, sizeof percent, " (%d%% match, offset %.3f s)", match, shift);
    if (std::fabs(shift) < 0.0005) {
        fs::remove(wav, ec);
        if (!fs::equivalent(fs::path(src), mp3, ec) &&
            !fs::copy_file(src, mp3, fs::copy_options::overwrite_existing, ec)) {
            msg = "cannot copy to " + mp3.string() + ": " + ec.message();
            return false;
        }
        msg = name + percent + " copied to " + mp3.string();
        return true;
    }
    // Cut the start, or pad it with silence, so that sample 0 is the reference's sample 0.
    const long long offset = std::llround(shift * rate) * channels;
    const long long total = static_cast<long long>(pcm.size()) - offset;
    if (total <= 0) {
        msg = name + ": the recording is too short";
        return false;
    }
    std::string data("RIFF\0\0\0\0WAVEfmt ", 16);
    auto put = [&](uint32_t v, int bytes) {
        for (int i = 0; i < bytes; ++i)
            data += char((v >> (8 * i)) & 0xFF);
    };
    put(16, 4);
    put(1, 2);
    put(uint32_t(channels), 2);
    put(uint32_t(rate), 4);
    put(uint32_t(rate * channels * 2), 4);
    put(uint32_t(channels * 2), 2);
    put(16, 2);
    data += "data";
    put(uint32_t(total * 2), 4);
    for (long long i = 0; i < total; ++i) {
        const long long at = i + offset;
        put(uint16_t(at >= 0 ? pcm[size_t(at)] : 0), 2);
    }
    const uint32_t riff = uint32_t(data.size() - 8);
    for (int i = 0; i < 4; ++i)
        data[size_t(4 + i)] = char((riff >> (8 * i)) & 0xFF);
    const fs::path tmp = fs::path(wav.string() + ".tmp");
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        out.write(data.data(), std::streamsize(data.size()));
        if (!out) {
            msg = "cannot write " + tmp.string();
            return false;
        }
    }
    fs::rename(tmp, wav, ec);
    if (ec) {
        msg = "cannot write " + wav.string() + ": " + ec.message();
        return false;
    }
    msg = name + percent + " lined up and saved as " + wav.string();
    return true;
}

} // namespace x2::audio
