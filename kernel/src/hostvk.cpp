// The computer's own Vulkan driver, for Windows programs, on x86-64 Linux: libvulkan_radeon.so (RADV) for AMD, or what the system has.
//
// The driver is loaded into the process of the Windows program, as Vulkan's structures are the same in 64-bit Windows and Linux.
// What differs is how functions are called. A program gets a small stub for each function, which goes to pn_vk_gate (enter.S): that
// changes to a stack of our own, puts the arguments where Linux has them, and calls the driver. No signal and no system call is
// needed for it, so a frame may have many thousands of calls.
#if defined(__x86_64__) && !defined(__ANDROID__)
#include "hostvk.hpp"

#include <dirent.h>
#include <dlfcn.h>
#include <sys/mman.h>
#include <ucontext.h>

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <mutex>
#include <string>
#include <vector>

#include "boot.hpp"
#include "log.hpp"
#include "syscall.hpp"
#include "thread.hpp"
#include "vm.hpp"

namespace pn {
namespace {

constexpr size_t kStack = 8 << 20;  // as Linux threads have: the shader compiler runs on it. Only what is used takes memory

struct Function {
    const char* name;
    const char* args;
    void* host;
    u64 stub;
};
Function g_functions[] = {
#define F(name, args) {name, args, nullptr, 0},
#include "../../driver/radeon/vk_table.inc"
#undef F
};

Function* find_function(const char* name) {
    auto* f = std::lower_bound(std::begin(g_functions), std::end(g_functions), name, [](const Function& a, const char* n) { return std::strcmp(a.name, n) < 0; });
    return f != std::end(g_functions) && std::strcmp(f->name, name) == 0 ? f : nullptr;
}

using GetProc = void* (*)(void*, const char*);
std::mutex g_mu;
GetProc g_instance_proc = nullptr;
std::atomic<bool> g_loaded{false};

// One per thread that has called the driver.
struct HostStack {
    u8* base = nullptr;
    ucontext_t uc{};  // where the program is, for those who suspend the thread or ask for its registers
    ~HostStack() {
        if (base) munmap(base, kStack);
    }
};
thread_local HostStack t_stack;

std::vector<std::string> drivers() {
    std::vector<std::string> out;
    for (const char* dir : {"/etc/vulkan/icd.d", "/usr/local/share/vulkan/icd.d", "/usr/share/vulkan/icd.d"}) {
        DIR* d = opendir(dir);
        if (!d) continue;
        while (dirent* e = readdir(d)) {
            const std::string file = e->d_name;
            if (!file.ends_with(".json") || file.find("i686") != std::string::npos || file.find("i386") != std::string::npos) continue;
            std::ifstream in(std::string(dir) + "/" + file);
            const std::string text((std::istreambuf_iterator<char>(in)), {});
            size_t at = text.find("\"library_path\"");
            if (at == std::string::npos || (at = text.find(':', at)) == std::string::npos || (at = text.find('"', at)) == std::string::npos) continue;
            const size_t end = text.find('"', at + 1);
            if (end == std::string::npos) continue;
            std::string lib = text.substr(at + 1, end - at - 1);
            if (lib.starts_with(".")) lib = std::string(dir) + "/" + lib;
            if (lib.find("lvp") != std::string::npos || lib.find("lavapipe") != std::string::npos) continue;  // draws with the processor
            out.push_back(std::move(lib));
        }
        closedir(d);
    }
    // AMD's first, of a computer with several.
    std::stable_partition(out.begin(), out.end(), [](const std::string& s) { return s.find("radeon") != std::string::npos; });
    return out;
}

bool make_stubs() {
    constexpr u32 kEach = 32;
    const u32 yield = syscall_number("NtYieldExecution");
    u64 base = 0, size = align_up((std::size(g_functions) + 1) * kEach, kPage);
    auto& as = AddressSpace::get();
    if (!nt_success(as.allocate(base, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE))) return false;
    std::memset(gp<void>(base), 0xCC, size);
    // The first: a system call that does nothing, on the way back to the program. There the thread sees what others want of it.
    u8 back[] = {0x50, 0x48, 0x83, 0xEC, 0x28,  // push rax; sub rsp, 0x28
                 0xB8, 0, 0, 0, 0, 0x0F, 0x05,  // mov eax, NtYieldExecution; syscall
                 0x48, 0x83, 0xC4, 0x28, 0x58, 0xC3};  // add rsp, 0x28; pop rax; ret
    std::memcpy(back + 6, &yield, 4);
    std::memcpy(gp<void>(base), back, sizeof back);
    extern u64 pn_vk_back asm("pn_vk_back");
    extern u8 gate[] asm("pn_vk_gate");
    pn_vk_back = base;
    u64 at = base;
    for (Function& f : g_functions) {
        at += kEach;
        u8 code[22] = {0x49, 0xBB, 0, 0, 0, 0, 0, 0, 0, 0,  // mov r11, &f
                       0x48, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xE0};  // mov rax, pn_vk_gate; jmp rax
        const u64 fn = reinterpret_cast<u64>(&f), to = reinterpret_cast<u64>(gate);
        std::memcpy(code + 2, &fn, 8);
        std::memcpy(code + 12, &to, 8);
        std::memcpy(gp<void>(at), code, sizeof code);
        f.stub = at;
    }
    u32 old = 0;
    return nt_success(as.protect(base, size, PAGE_EXECUTE_READ, old));
}

bool load() {  // g_mu held
    static bool tried = false;
    if (tried) return g_loaded;
    tried = true;
    for (const std::string& lib : drivers()) {
        void* h = dlopen(lib.c_str(), RTLD_NOW | RTLD_LOCAL);
        if (!h) {
            logf("[vulkan] %s", dlerror());
            continue;
        }
        if (auto negotiate = reinterpret_cast<int (*)(u32*)>(dlsym(h, "vk_icdNegotiateLoaderICDInterfaceVersion"))) {
            u32 version = 5;
            negotiate(&version);
        }
        g_instance_proc = reinterpret_cast<GetProc>(dlsym(h, "vk_icdGetInstanceProcAddr"));
        if (!g_instance_proc) continue;
        host_text_changed();
        if (!make_stubs()) return false;
        PN_INFO("[vulkan] %s, in the process of the program", lib.c_str());
        g_loaded = true;
        return true;
    }
    return false;
}

}  // namespace

// From pn_vk_gate, still on the program's stack. `args`: the arguments as Windows has them, of which the first four are in the
// room that the caller left for them; `floats`: xmm0 to xmm3. Gives the stack to go on with: six integer registers, four for
// floating point, the function, and what goes on the stack.
extern "C" u64* pn_vk_enter(const Function* f, const u64* args, const u64* floats, const u64* saved) {
    host_call_begin();
    HostStack& s = t_stack;
    if (!s.base) {
        void* p = mmap(nullptr, kStack, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_STACK, -1, 0);
        if (p == MAP_FAILED) fatal("no memory for a stack of the Vulkan driver");
        mprotect(p, kPage, PROT_NONE);
        s.base = static_cast<u8*>(p);
    }
    if (Thread* th = t_self) {
        auto& g = s.uc.uc_mcontext.gregs;
        g[REG_CSGSFS] = 0x33;
        g[REG_RIP] = static_cast<greg_t>(args[-1]);
        g[REG_RSP] = reinterpret_cast<greg_t>(args);
        g[REG_RBP] = static_cast<greg_t>(args[-2]);
        g[REG_RDI] = static_cast<greg_t>(saved[-1]);
        g[REG_RSI] = static_cast<greg_t>(saved[-2]);
        g[REG_RBX] = static_cast<greg_t>(saved[-3]);
        g[REG_R12] = static_cast<greg_t>(saved[-4]);
        g[REG_R13] = static_cast<greg_t>(saved[-5]);
        g[REG_R14] = static_cast<greg_t>(saved[-6]);
        g[REG_R15] = static_cast<greg_t>(saved[-7]);
        th->in_call.store(&s.uc);
    }
    u64* out = reinterpret_cast<u64*>(s.base + kStack - 64 * 8);
    u32 ints = 0, fs = 0, more = 0;
    for (u32 i = 0; f->args[i]; ++i) {
        const char kind = f->args[i];
        if (kind == 'f') {
            out[6 + fs++] = i < 4 ? floats[i] : args[i];  // never more than three
            continue;
        }
        const u64 v = kind == 'a' ? 0 : args[i];
        if (ints < 6) out[ints++] = v;
        else out[12 + more++] = v;
    }
    out[10] = reinterpret_cast<u64>(f->host);
    return out;
}

// Whether the thread has to look at what others want of it before it goes on.
extern "C" bool pn_vk_leave() {
    Thread* th = t_self;
    bool look = th && th->control.load();
    if (th && !look) {
        th->in_call.store(nullptr);
        // Whoever asked for something just before took in_call for a sign that this thread looks here.
        if ((look = th->control.load())) th->in_call.store(&t_stack.uc);
    }
    host_call_end();
    return look;
}

bool hostvk_loaded() { return g_loaded.load(std::memory_order_relaxed); }

bool hostvk_available() {
    static const bool yes = [] {
        const char* v = std::getenv("POCKETNT_GPU");
        return !(v && *v == '0') && !drivers().empty();
    }();
    return yes;
}

bool hostvk_memory(u64 addr, u64 len) {
    if (!hostvk_loaded() || addr + len < addr) return false;
    const u64 from = align_down(addr, kPage), to = align_up(addr + std::max<u64>(len, 1), kPage);
    // Of nothing that is mapped there is something to be told. msync leaves memory of a device as it is.
    return msync(gp<void>(from), to - from, MS_ASYNC) == 0;
}

NTSTATUS hostvk_escape(hostvk::Escape& e) {
    if (g_wow || !hostvk_available() || !e.name) return st::NOT_SUPPORTED;
    e.result = 0;
    const char* name = gp<const char>(e.name);
    Function* f = find_function(name);
    std::lock_guard lk(g_mu);
    if (!load()) return st::NOT_SUPPORTED;
    if (!f) return st::SUCCESS;
    void* handle = gp<void>(e.handle);
    if (e.op == hostvk::Escape::Device) {
        // Only what the device was made with is there. The function itself is the instance's, which goes to the device's own; the
        // program's side has asked for that one before.
        static const Function* const device_proc = find_function("vkGetDeviceProcAddr");
        if (f->host && device_proc->host && reinterpret_cast<GetProc>(device_proc->host)(handle, name)) e.result = f->stub;
        return st::SUCCESS;
    }
    if (e.op != hostvk::Escape::Instance) return st::INVALID_PARAMETER;
    void* host = g_instance_proc(handle, name);
    if (!host) return st::SUCCESS;
    f->host = host;
    e.result = f->stub;
    return st::SUCCESS;
}

}  // namespace pn
#else
#include "hostvk.hpp"
namespace pn {
bool hostvk_available() { return false; }
NTSTATUS hostvk_escape(hostvk::Escape&) { return st::NOT_SUPPORTED; }
bool hostvk_loaded() { return false; }
bool hostvk_memory(u64, u64) { return false; }
}  // namespace pn
#endif
