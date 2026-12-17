#pragma once

namespace tsx {
// Main thread only. Disabled outside an explicit measurement run.
void beginShutdownTrace();
void shutdownStep(const char *stage);
}
