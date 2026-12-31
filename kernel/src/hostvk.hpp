// The computer's own Vulkan driver, for Windows programs, on x86-64 Linux.
#pragma once
#include "../../driver/common/hostvk.hpp"
#include "nt.hpp"

namespace pn {

bool hostvk_available();                 // a driver is installed, and POCKETNT_GPU is not 0
NTSTATUS hostvk_escape(hostvk::Escape& e);
bool hostvk_loaded();                    // in this process
bool hostvk_memory(u64 addr, u64 len);  // memory that the driver has mapped, of which AddressSpace does not know

}  // namespace pn
