// Import-table slots of a loaded module: find one, swap its pointer. A swapped slot calls our
// function; ours calls the value the slot held before (which may already be another mod's
// hook), so hooks chain instead of replacing each other.
#pragma once

namespace phys::iat {

// The slot through which `module` calls `function` imported from `dll` (case-insensitive),
// or null when the module does not import it by name.
void** FindImport(void* module, const char* dll, const char* function);

// Writes `replacement` into the slot and returns the previous value (null on failure).
void* Patch(void** slot, void* replacement);

}  // namespace phys::iat
