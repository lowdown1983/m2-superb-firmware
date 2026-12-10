#include "debug.h"

namespace dbg {
bool enabled = false;  // runtime-toggled via `debug on` / `debug off`

// Single global fragment buffer for the SD mirror (see debug.h).
// One buffer for all TUs so SD matches USB exactly.
char lineBuf_[256];
uint8_t lineLen_ = 0;
} // namespace dbg
