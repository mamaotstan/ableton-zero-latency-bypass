#pragma once

namespace azlb {

// Called periodically on Ableton's main UI thread (e.g. from NeedsUpdate).
void PollMenuUI();

// Requests immediate menu bar label & checkmark synchronization.
void NotifyMenuUIChanged();

// Restores window subclass and unregisters hotkey on unload.
void ShutdownMenuUI();

} // namespace azlb
