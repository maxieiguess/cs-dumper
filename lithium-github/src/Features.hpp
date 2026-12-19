#pragma once
#include <memory>
#include <string>
#include <thread>

#include "Binds.hpp"
#include "Game.hpp"
#include "Offsets.hpp"
#include "Process.hpp"
#include "Settings.hpp"

namespace li {

// The only thread that reads the game: it captures a snapshot, publishes it to the hub for the overlay, and runs
// triggerbot, aimbot, rcs, hit sounds, no-flash and fov on its own ~1 kHz thread. Bunny hop runs on a second thread
// that polls only the local ground flag, so landing is detected without waiting for a full capture.
// The first thread is also the single writer of the bind engine. The destructor stops both threads, releases every
// input they may be holding and restores the fov value it changed.
class FeatureRunner {
public:
    FeatureRunner(const Process& process, std::shared_ptr<const OffsetSet> offsets, const SettingsStore& settings,
                  BindEngine& binds, SnapshotHub& hub);
    ~FeatureRunner();
    FeatureRunner(const FeatureRunner&) = delete;
    FeatureRunner& operator=(const FeatureRunner&) = delete;

private:
    void Loop(std::stop_token stop);
    void BhopLoop(std::stop_token stop);

    const Process& proc_;
    std::shared_ptr<const OffsetSet> offsets_;
    const SettingsStore& settings_;
    BindEngine& binds_;
    SnapshotHub& hub_;
    GameReader reader_;
    std::jthread thread_;
    std::jthread bhopThread_;
};

}  // namespace li
