#include <Geode/Geode.hpp>
#include <Geode/modify/FMODAudioEngine.hpp>

#include <algorithm>
#include <filesystem>
#include <string>

using namespace geode::prelude;

namespace {
    bool s_volumeOverridden = false;
    float s_previousBackgroundVolume = 1.0f;

    bool isReadableFile(std::filesystem::path const& path) {
        if (path.empty()) return false;
        std::error_code ec;
        return std::filesystem::is_regular_file(path, ec) && !ec;
    }

    bool originalSongExists(gd::string const& rawPath) {
        std::filesystem::path path(rawPath.c_str());
        if (isReadableFile(path)) return true;

        std::error_code ec;
        auto absolute = std::filesystem::current_path(ec) / path;
        if (!ec && isReadableFile(absolute)) return true;
        return false;
    }

    void restoreBackgroundVolume(FMODAudioEngine* engine) {
        if (s_volumeOverridden) {
            engine->setBackgroundMusicVolume(s_previousBackgroundVolume);
            s_volumeOverridden = false;
        }
    }
}

class $modify(FallbackMusicAudioEngine, FMODAudioEngine) {
    void playMusic(gd::string path, bool shouldLoop, float fadeInTime, int channel) {
        auto mod = Mod::get();

        // Diagnostic messages for the next Geode log.
        auto debugFallback =
            mod->getSettingValue<std::filesystem::path>("fallback-file");

        log::info("FallbackMusic: playMusic called");
        log::info("FallbackMusic: requested path = {}", path.c_str());
        log::info("FallbackMusic: enabled = {}",
            mod->getSettingValue<bool>("enabled"));
        log::info("FallbackMusic: fallback path = {}",
            debugFallback.string());
        log::info("FallbackMusic: fallback exists = {}",
            isReadableFile(debugFallback));

        if (!mod->getSettingValue<bool>("enabled")) {
            restoreBackgroundVolume(this);
            FMODAudioEngine::playMusic(path, shouldLoop, fadeInTime, channel);
            return;
        }

        auto fallbackPath =
            mod->getSettingValue<std::filesystem::path>("fallback-file");

        if (originalSongExists(path)) {
            restoreBackgroundVolume(this);
            FMODAudioEngine::playMusic(path, shouldLoop, fadeInTime, channel);
            return;
        }

        if (!isReadableFile(fallbackPath)) {
            restoreBackgroundVolume(this);
            FMODAudioEngine::playMusic(path, shouldLoop, fadeInTime, channel);
            return;
        }

        std::error_code ec;
        auto requested = std::filesystem::weakly_canonical(
            std::filesystem::path(path.c_str()), ec
        );
        ec.clear();
        auto fallback = std::filesystem::weakly_canonical(fallbackPath, ec);

        if (!ec && requested == fallback) {
            FMODAudioEngine::playMusic(path, shouldLoop, fadeInTime, channel);
            return;
        }

        if (!s_volumeOverridden) {
            s_previousBackgroundVolume = this->getBackgroundMusicVolume();
            s_volumeOverridden = true;
        }

        auto replacementText = fallbackPath.string();
        gd::string replacement(replacementText.c_str());

        FMODAudioEngine::playMusic(
            replacement, shouldLoop, fadeInTime, channel
        );

        auto volume = static_cast<float>(
            mod->getSettingValue<double>("volume")
        );
        volume = std::clamp(volume, 0.0f, 1.0f);
        this->setBackgroundMusicVolume(s_previousBackgroundVolume * volume);

        log::info("Using fallback music: {}", replacementText);
    }
};

$on_mod(Loaded) {
    log::info("Fallback Music loaded.");
}
