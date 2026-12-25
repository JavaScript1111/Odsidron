# Third-party code

Obsidronium (the engine in `src/`) and the studio in `android/app/src/main/cpp/` are the project's
own code and are covered by the [LICENSE](LICENSE) in this repository.

The following components are vendored or provided by the build environment. They keep their own
licenses; nothing here changes them.

| Component | Where | License |
| --- | --- | --- |
| miniaudio (David Reid) | `src/third_party/miniaudio.h` | Dual: Unlicense **or** MIT No Attribution. See the header. |
| stb_image (Sean Barrett) | `src/third_party/stb_image.h` | Public domain / MIT. See the header. |
| stb_truetype (Sean Barrett) | `android/app/src/main/cpp/stb_truetype.h` | Public domain / MIT. See the header. |
| Vulkan headers and loader | Android NDK (`vulkan/vulkan.h`) | Apache License 2.0 (Khronos Group). |
| Android NDK / Jetpack | build environment | Apache License 2.0 (Android Open Source Project). |

The build never downloads these at compile time: everything is either in `src/third_party/`,
in `android/app/src/main/cpp/`, or shipped with the NDK.

## Asset rules

Games and projects made **with** the studio belong to whoever made them. The exported APK contains
the project's own scripts, models and textures plus the runtime from this repository, so an exported
game has to carry this `LICENSE` and `THIRD_PARTY.md` with it (the export dialog links to them).
