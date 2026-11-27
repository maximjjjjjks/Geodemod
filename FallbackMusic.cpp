#include <Geode/Geode.hpp>
#include <Geode/modify/FMODAudioEngine.hpp>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>

using namespace geode::prelude;
namespace fs = std::filesystem;

namespace {
    // Файл существует, не пустой и реально открывается на чтение.
    // (is_regular_file недостаточно: на Android файл может "существовать",
    // но быть недоступен из-за прав.)
    bool canRead(fs::path const& p) {
        if (p.empty()) return false;
        std::error_code ec;
        if (!fs::is_regular_file(p, ec) || ec) return false;
        auto size = fs::file_size(p, ec);
        if (ec || size == 0) return false;
        std::ifstream in(p, std::ios::binary);
        return in.good();
    }

    // Скачанные песни GD лежат как "<id>.mp3" (имя из одних цифр).
    // Встроенные песни ("StereoMadness.mp3", "menuLoop.mp3") лежат внутри APK,
    // обычной файловой системой их не проверить, поэтому их не трогаем.
    bool isCustomSongPath(std::string const& raw) {
        if (raw.empty()) return false;
        auto stem = fs::path(raw).stem().string();
        return !stem.empty() && std::all_of(stem.begin(), stem.end(), [](unsigned char c) {
            return std::isdigit(c) != 0;
        });
    }

    bool songExists(std::string const& raw) {
        fs::path p(raw);
        if (canRead(p)) return true;
        if (p.is_absolute()) return false;
        return CCFileUtils::sharedFileUtils()->isFileExist(raw);
    }

    constexpr char const* kExts[] = {
        ".mp3", ".ogg", ".wav", ".flac", ".aiff", ".m4a"
    };

    // Возвращает путь к читаемому fallback-файлу или пустой путь.
    // Выбранный файл копируется в папку данных мода, чтобы он не пропал
    // (временные файлы файлового пикера на Android могут удаляться)
    // и всегда был доступен игре.
    fs::path getFallbackFile() {
        static std::string s_key;
        static fs::path s_result;

        auto mod = Mod::get();

        fs::path chosen = mod->getSettingValue<fs::path>("fallback-file");
        if (chosen.empty()) {
            auto manual = mod->getSettingValue<std::string>("fallback-path");
            if (!manual.empty()) chosen = fs::path(manual);
        }

        std::error_code ec;
        std::string key = chosen.string();
        bool chosenOk = canRead(chosen);
        if (chosenOk) {
            key += "|" + std::to_string(fs::file_size(chosen, ec));
            ec.clear();
            key += "|" + std::to_string(
                fs::last_write_time(chosen, ec).time_since_epoch().count()
            );
            ec.clear();
        }

        if (key == s_key && !s_result.empty() && canRead(s_result)) {
            return s_result;
        }

        auto saveDir = mod->getSaveDir();
        fs::path result;

        if (chosenOk) {
            auto ext = chosen.extension().string();
            auto copy = saveDir / ("fallback" + ext);

            bool same = fs::exists(copy, ec) && fs::equivalent(chosen, copy, ec);
            ec.clear();

            if (same) {
                result = copy;
            } else {
                fs::create_directories(saveDir, ec);
                ec.clear();
                fs::copy_file(chosen, copy, fs::copy_options::overwrite_existing, ec);
                if (!ec && canRead(copy)) {
                    result = copy;
                    // убрать устаревшие копии с другим расширением
                    for (auto const* e : kExts) {
                        if (ext != e) {
                            std::error_code rec;
                            fs::remove(saveDir / (std::string("fallback") + e), rec);
                        }
                    }
                } else {
                    log::warn("FallbackMusic: could not copy fallback file ({}), using original path", ec.message());
                    result = chosen;
                }
            }
        } else {
            // Файл не выбран/недоступен: ищем fallback.* в папке данных мода.
            // Туда можно просто положить файл руками.
            for (auto const* e : kExts) {
                auto candidate = saveDir / (std::string("fallback") + e);
                if (canRead(candidate)) {
                    result = candidate;
                    break;
                }
            }
        }

        s_key = key;
        s_result = result;
        if (!result.empty()) {
            log::info("FallbackMusic: fallback file = {}", result.string());
        }
        return result;
    }

    float userVolume() {
        auto v = static_cast<float>(Mod::get()->getSettingValue<double>("volume"));
        return std::clamp(v, 0.0f, 1.0f);
    }

    // Если оригинальной песни нет — возвращает путь к fallback.
    std::optional<std::string> maybeReplace(char const* original, char const* func) {
        auto mod = Mod::get();
        if (!mod->getSettingValue<bool>("enabled")) return std::nullopt;

        std::string orig = original ? original : "";
        if (!isCustomSongPath(orig)) return std::nullopt;
        if (songExists(orig)) return std::nullopt;

        auto fb = getFallbackFile();
        if (fb.empty()) {
            static bool warned = false;
            if (!warned) {
                warned = true;
                log::warn("FallbackMusic: song '{}' is missing but no readable fallback file is set", orig);
            }
            return std::nullopt;
        }

        log::info("FallbackMusic [{}]: '{}' is missing -> '{}'", func, orig, fb.string());
        return fb.string();
    }
}

class $modify(FallbackMusicAudioEngine, FMODAudioEngine) {
    void playMusic(gd::string path, bool shouldLoop, float fadeInTime, int channel) {
        if (auto r = maybeReplace(path.c_str(), "playMusic")) {
            FMODAudioEngine::playMusic(gd::string(r->c_str()), shouldLoop, fadeInTime, channel);
            return;
        }
        FMODAudioEngine::playMusic(path, shouldLoop, fadeInTime, channel);
    }

    // Именно этот вызов GD использует для музыки уровня в 2.2.
    void loadMusic(
        gd::string path, float speed, float p2, float volume,
        bool shouldLoop, int musicID, int channelID, bool dontReset
    ) {
        if (auto r = maybeReplace(path.c_str(), "loadMusic")) {
            FMODAudioEngine::loadMusic(
                gd::string(r->c_str()), speed, p2, volume * userVolume(),
                shouldLoop, musicID, channelID, dontReset
            );
            return;
        }
        FMODAudioEngine::loadMusic(
            path, speed, p2, volume, shouldLoop, musicID, channelID, dontReset
        );
    }

    void queueStartMusic(
        gd::string path, float pitch, float p2, float volume, bool loop,
        int start, int end, int fadeIn, int fadeOut, int musicID,
        bool p10, int channelID, bool noPrepare, bool dontReset
    ) {
        if (auto r = maybeReplace(path.c_str(), "queueStartMusic")) {
            FMODAudioEngine::queueStartMusic(
                gd::string(r->c_str()), pitch, p2, volume * userVolume(), loop,
                start, end, fadeIn, fadeOut, musicID, p10, channelID,
                noPrepare, dontReset
            );
            return;
        }
        FMODAudioEngine::queueStartMusic(
            path, pitch, p2, volume, loop, start, end, fadeIn, fadeOut,
            musicID, p10, channelID, noPrepare, dontReset
        );
    }

    void loadAndPlayMusic(gd::string path, unsigned int time, int musicID) {
        if (auto r = maybeReplace(path.c_str(), "loadAndPlayMusic")) {
            FMODAudioEngine::loadAndPlayMusic(gd::string(r->c_str()), time, musicID);
            return;
        }
        FMODAudioEngine::loadAndPlayMusic(path, time, musicID);
    }
};

$on_mod(Loaded) {
    log::info("Fallback Music loaded.");
}
