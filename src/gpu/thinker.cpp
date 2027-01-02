#include "gpu/thinker.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

#include "core/util.h"
#include "sim/minds.h"

#ifdef _WIN32
#include <windows.h>
#define CL_CALL __stdcall
#else
#include <dlfcn.h>
#define CL_CALL
#endif

namespace {

#define GLOBAL global
#define THINK_CORE(...) #__VA_ARGS__
const char* kCore =
#include "sim/think.inl"
    ;
#undef THINK_CORE
#undef GLOBAL

const char* kHead =
    "#define GLOBAL global\n"
    "#define asFloat as_float\n"
    "#pragma OPENCL FP_CONTRACT OFF\n";
const char* kKernel = R"CL(
kernel void think(global const uint* in, global uint* mind, global const uint* program, global const uint* refs, global const uint* rules,
                  global const uint* steps, global const uint* acts, global const uint* know, global const uint* need, global const uint* masks, global const uint* needGoal) {
  const uint i = (uint)get_global_id(0);
  thinkOne(in + (i / 16) * 16 * (MAX_WORDS + MAX_NUMS + 1) + i % 16, mind + (i / 16) * 16 * MIND_FIELDS + i % 16, MAX_WORDS, MAX_NUMS, NEEDS, PROGRAMS,
           program, refs, rules, steps, acts, know, need, masks, needGoal);
}
)CL";

using Handle = void*;

// The few calls of OpenCL 1.2 that this needs, and the numbers from cl.h that go with them.
constexpr uint64_t kGpu = 4, kReadWrite = 1, kReadOnly = 4, kHostMemory = 16, kCopy = 32;
constexpr unsigned kName = 0x102B, kBuildLog = 0x1183;
struct Calls {
  int(CL_CALL* platforms)(unsigned, Handle*, unsigned*) = nullptr;
  int(CL_CALL* devices)(Handle, uint64_t, unsigned, Handle*, unsigned*) = nullptr;
  int(CL_CALL* deviceInfo)(Handle, unsigned, size_t, void*, size_t*) = nullptr;
  Handle(CL_CALL* context)(const intptr_t*, unsigned, const Handle*, void*, void*, int*) = nullptr;
  Handle(CL_CALL* queue)(Handle, Handle, uint64_t, int*) = nullptr;
  Handle(CL_CALL* buffer)(Handle, uint64_t, size_t, void*, int*) = nullptr;
  Handle(CL_CALL* source)(Handle, unsigned, const char**, const size_t*, int*) = nullptr;
  int(CL_CALL* build)(Handle, unsigned, const Handle*, const char*, void*, void*) = nullptr;
  int(CL_CALL* buildInfo)(Handle, Handle, unsigned, size_t, void*, size_t*) = nullptr;
  Handle(CL_CALL* kernel)(Handle, const char*, int*) = nullptr;
  int(CL_CALL* arg)(Handle, unsigned, size_t, const void*) = nullptr;
  int(CL_CALL* write)(Handle, Handle, unsigned, size_t, size_t, const void*, unsigned, const Handle*, Handle*) = nullptr;
  int(CL_CALL* read)(Handle, Handle, unsigned, size_t, size_t, void*, unsigned, const Handle*, Handle*) = nullptr;
  int(CL_CALL* run)(Handle, Handle, unsigned, const size_t*, const size_t*, const size_t*, unsigned, const Handle*, Handle*) = nullptr;
  void*(CL_CALL* map)(Handle, Handle, unsigned, uint64_t, size_t, size_t, unsigned, const Handle*, Handle*, int*) = nullptr;
  int(CL_CALL* unmap)(Handle, Handle, void*, unsigned, const Handle*, Handle*) = nullptr;
  int(CL_CALL* finish)(Handle) = nullptr;
  int(CL_CALL* freeBuffer)(Handle) = nullptr;
  int(CL_CALL* freeKernel)(Handle) = nullptr;
  int(CL_CALL* freeProgram)(Handle) = nullptr;
  int(CL_CALL* freeQueue)(Handle) = nullptr;
  int(CL_CALL* freeContext)(Handle) = nullptr;

  bool load() {
#ifdef _WIN32
    const HMODULE lib = LoadLibraryExA("OpenCL.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    auto find = [&](const char* name) { return (void*)GetProcAddress(lib, name); };
#else
    void* lib = dlopen("libOpenCL.so.1", RTLD_NOW | RTLD_LOCAL);
    auto find = [&](const char* name) { return dlsym(lib, name); };
#endif
    if (!lib) return false;
    bool all = true;
    auto get = [&](auto& fn, const char* name) {
      void* p = find(name);
      std::memcpy(&fn, &p, sizeof p);
      all = all && p;
    };
    get(platforms, "clGetPlatformIDs"), get(devices, "clGetDeviceIDs"), get(deviceInfo, "clGetDeviceInfo"), get(context, "clCreateContext");
    get(queue, "clCreateCommandQueue"), get(buffer, "clCreateBuffer"), get(source, "clCreateProgramWithSource"), get(build, "clBuildProgram");
    get(buildInfo, "clGetProgramBuildInfo"), get(kernel, "clCreateKernel"), get(arg, "clSetKernelArg"), get(write, "clEnqueueWriteBuffer");
    get(read, "clEnqueueReadBuffer"), get(run, "clEnqueueNDRangeKernel"), get(map, "clEnqueueMapBuffer"), get(unmap, "clEnqueueUnmapMemObject");
    get(finish, "clFinish"), get(freeBuffer, "clReleaseMemObject"), get(freeKernel, "clReleaseKernel"), get(freeProgram, "clReleaseProgram");
    get(freeQueue, "clReleaseCommandQueue"), get(freeContext, "clReleaseContext");
    return all;
  }
};

}  // namespace

namespace gpu {

struct Thinker::Impl {
  Calls cl;
  Handle device = nullptr, context = nullptr, queue = nullptr, program = nullptr, kernel = nullptr;
  Handle in = nullptr, mind = nullptr;          // on the card
  Handle hostIn = nullptr, hostMind = nullptr;  // in memory that the card reads without the driver copying it first
  void *hostInAt = nullptr, *hostMindAt = nullptr;
  std::vector<Handle> tables;
  uint32_t version = 0;
  const Minds* of = nullptr;

  void drop() {
    if (queue) cl.finish(queue);
    if (hostInAt) cl.unmap(queue, hostIn, hostInAt, 0, nullptr, nullptr);
    if (hostMindAt) cl.unmap(queue, hostMind, hostMindAt, 0, nullptr, nullptr);
    if (queue) cl.finish(queue);
    for (Handle* b : {&in, &mind, &hostIn, &hostMind})
      if (*b) cl.freeBuffer(*b), *b = nullptr;
    for (Handle t : tables)
      if (t) cl.freeBuffer(t);
    tables.clear();
    if (kernel) cl.freeKernel(kernel);
    if (program) cl.freeProgram(program);
    hostInAt = hostMindAt = nullptr, kernel = program = nullptr, of = nullptr;
  }

  // Everything on the card that depends on the programs, the needs or the number of villagers.
  bool prepare(Minds& minds, std::string& why) {
    drop();
    int e = 0;
    const ThinkTables& t = minds.tables;
    const char* text[] = {kHead, kCore, kKernel};
    program = cl.source(context, 3, text, nullptr, &e);
    if (e) return why = util::fmt("clCreateProgramWithSource: %d", e), false;
    const std::string options = util::fmt("-DMAX_WORDS=%uu -DMAX_NUMS=%uu -DNEEDS=%uu -DPROGRAMS=%uu -DMIND_FIELDS=%uu", t.words, (unsigned)MN_Count, t.needs, t.programs, minds.mindFields());
    if ((e = cl.build(program, 1, &device, options.c_str(), nullptr, nullptr)) != 0) {
      std::string said(8000, '\0');
      cl.buildInfo(program, device, kBuildLog, said.size() - 1, said.data(), nullptr);
      return why = util::fmt("clBuildProgram: %d ", e) + said.c_str(), false;
    }
    kernel = cl.kernel(program, "think", &e);
    if (e) return why = util::fmt("clCreateKernel: %d", e), false;

    const size_t inBytes = minds.inWords() * 4, mindBytes = minds.mindWords() * 4;
    auto make = [&](uint64_t flags, size_t bytes, const void* from) {
      int bad = 0;
      Handle b = cl.buffer(context, flags | (from ? kCopy : 0), bytes ? bytes : 4, const_cast<void*>(from), &bad);
      if (bad) e = bad;
      return b;
    };
    in = make(kReadWrite, inBytes, nullptr), mind = make(kReadWrite, mindBytes, nullptr);
    hostIn = make(kReadWrite | kHostMemory, inBytes, nullptr), hostMind = make(kReadWrite | kHostMemory, mindBytes, nullptr);
    for (auto* v : {&t.program, &t.refs, &t.rules, &t.steps, &t.acts, &t.know, &t.need, &t.masks, &t.needGoal}) tables.push_back(make(kReadOnly, v->size() * 4, v->empty() ? nullptr : v->data()));
    if (e) return why = util::fmt("clCreateBuffer: %d", e), false;
    std::vector<Handle> args = {in, mind};
    args.insert(args.end(), tables.begin(), tables.end());
    for (unsigned i = 0; i < args.size(); ++i)
      if ((e = cl.arg(kernel, i, sizeof(Handle), &args[i])) != 0) return why = util::fmt("clSetKernelArg %u: %d", i, e), false;
    hostInAt = cl.map(queue, hostIn, 1, 3, 0, inBytes, 0, nullptr, nullptr, &e);
    if (!e) hostMindAt = cl.map(queue, hostMind, 1, 3, 0, mindBytes, 0, nullptr, nullptr, &e);
    if (e) return why = util::fmt("clEnqueueMapBuffer: %d", e), false;
    minds.moveTo((uint32_t*)hostInAt, (uint32_t*)hostMindAt);
    version = minds.version(), of = &minds;
    return true;
  }
};

std::unique_ptr<Thinker> Thinker::open(std::string& why) {
  std::unique_ptr<Thinker> t(new Thinker);
  t->impl_ = std::make_unique<Impl>();
  Impl& g = *t->impl_;
  if (!g.cl.load()) return why = "there is no OpenCL on this computer", nullptr;
  Handle found[8];
  unsigned n = 0;
  if (g.cl.platforms(8, found, &n) != 0) n = 0;
  for (unsigned i = 0; i < n && i < 8 && !g.device; ++i) {
    unsigned d = 0;
    if (g.cl.devices(found[i], kGpu, 1, &g.device, &d) != 0 || d == 0) g.device = nullptr;
  }
  if (!g.device) return why = "OpenCL finds no graphics card", nullptr;
  char name[256] = {};
  g.cl.deviceInfo(g.device, kName, sizeof name - 1, name, nullptr);
  t->device_ = name;
  int e = 0;
  g.context = g.cl.context(nullptr, 1, &g.device, nullptr, nullptr, &e);
  if (!e) g.queue = g.cl.queue(g.context, g.device, 0, &e);
  if (e) return why = util::fmt("%s does not answer: %d", name, e), nullptr;
  return t;
}

Thinker::~Thinker() {
  if (!impl_) return;
  impl_->drop();
  if (impl_->queue) impl_->cl.freeQueue(impl_->queue);
  if (impl_->context) impl_->cl.freeContext(impl_->context);
}

void Thinker::release(Minds& minds) {
  if (impl_->of == &minds && impl_->version == minds.version()) minds.moveHome();
  impl_->drop();
}

bool Thinker::think(Minds& minds, std::string& why) {
  Impl& g = *impl_;
  if (minds.size() == 0) return true;
  if ((g.of != &minds || g.version != minds.version()) && !g.prepare(minds, why)) {
    release(minds);
    return false;
  }
  const size_t n = minds.size(), inBytes = minds.inWords() * 4, mindBytes = minds.mindWords() * 4;
  int e = g.cl.write(g.queue, g.in, 0, 0, inBytes, minds.in(), 0, nullptr, nullptr);
  if (!e) e = g.cl.write(g.queue, g.mind, 0, 0, mindBytes, minds.mind(), 0, nullptr, nullptr);
  if (!e) e = g.cl.run(g.queue, g.kernel, 1, nullptr, &n, nullptr, 0, nullptr, nullptr);
  // All of it in one wait. A card that gives up says so here; what was being read is then only as good as the card.
  if (!e) e = g.cl.read(g.queue, g.mind, 1, 0, mindBytes, minds.mind(), 0, nullptr, nullptr);
  if (!e) return true;
  why = util::fmt("%s gave up: %d", device_.c_str(), e);
  release(minds);
  return false;
}

}  // namespace gpu
