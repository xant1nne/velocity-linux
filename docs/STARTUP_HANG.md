# Startup hang: early native Vulkan hooks

User report, 2026-12-26: CS2 starts without the loader; with `libvelocity.so`, startup stops after the native Vulkan hook attachment message, before the reported load of `libclient.so`. The main thread's abbreviated stack waits in a tier0 thread barrier through filesystem/material initialization. The velocity worker shown is sleeping. Logs/backtraces include different launch PIDs, and no complete all-thread dump or exact loaded binary hash was supplied.

These observations implicate the injected startup path but do not identify a proven deadlock owner, prove recursion, or establish that combat scanning is involved. The combat patches did not previously modify the Vulkan hook source files. This source mitigation addresses concrete locking risks found while inspecting that startup path; it has not been compiled or reproduced in a game.

## Source changes

- `core/hooks/impl/native_render.inl`: defer native Vulkan discovery/attachment until module enumeration reports `libclient.so`. The renderer startup path is therefore not intercepted while the client module is absent. The pre-existing first-presentation/swapchain-recreation path remains necessary for attaching after initial swapchain creation; delayed attachment and resize/recreation need live verification.
- Bootstrap no longer holds `callback_guard` across dispatch installation. Installation uses `dlopen`, and module enumeration uses `dl_iterate_phdr`; invoking loader operations under a callback guard creates a possible lock-order inversion with game/module initialization.
- Renderer snapshots resolve SDL/Vulkan dispatches outside the callback guard, then briefly acquire it to publish copied device/queue metadata. Callers release their own guard before requesting a snapshot.
- Native create-device/get-queue calls run before acquiring the metadata guard. Original destroy-device/destroy-swapchain calls run after releasing it. Overlay cleanup still requires serialized state and retains its existing GPU-idle work; this is not an exhaustive rewrite of every external operation under the global guard.
- Swapchain creation copies device/instance metadata under the guard, releases it for WSI/driver calls, and reacquires it only to publish the constructed chain/image metadata. Unknown devices fall through to the original creation function. Present fallback paths release the guard before calling the next present function.
- `VELOCITY_DISABLE_NATIVE_RENDER=1` prevents the native-render bootstrap worker from starting. It leaves other library initialization/diagnostics enabled, so it is a renderer-isolation control, not equivalent to launching without the library. The variable is read only by a binary built from these updated sources.

New diagnostics distinguish `native Vulkan hooks deferred until libclient.so is loaded` from the existing successful hook-attachment message. Deferral itself is not a hang or a timeout condition.

## Validation and next observation

No compiler, linker or game launch was invoked. Static C++ parsing is compared with the repository base, whitespace is checked, and both standalone startup and cumulative patches are reconstructed against their stated source bases. These checks cannot establish lock correctness or successful startup.

After building on the user's host, first compare startup with the loader and `VELOCITY_DISABLE_NATIVE_RENDER=1`, then with normal delayed attachment. Preserve the resulting logs and the loaded library hash. If a hang remains, collect `thread apply all bt full` from that same live process, without killing it before collection. Include the entire output, not only waiting threads or the main-thread excerpt. The current evidence is insufficient to label a particular `CThreadBarrier` wait as the cause.
