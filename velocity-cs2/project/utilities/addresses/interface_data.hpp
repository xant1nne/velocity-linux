
// ================================================================================
// Source Distribution:
//   Bot:     https://t.me/imguisource_bot
//   Primary: https://t.me/ImGui_Source_FIXNEY (ImGui Source)
//   Second:  https://t.me/il2cpp_src (shit src 🧨)
// ================================================================================

#pragma once
#include <array>
#include <cstdint>
#include <string_view>
namespace linux_interface_data {
struct binding { std::string_view module, build_id, name; std::uintptr_t registration_rva, factory_rva, singleton_rva; };
inline constexpr std::array<binding, 32> bindings{{
    {"libclient.so", "2315addf9eb584bad7baaf02b7b56946d3e41967", "ClientToolsInfo_001", 0x493ac40, 0x18f1450, 0x493ac60},
    {"libclient.so", "2315addf9eb584bad7baaf02b7b56946d3e41967", "GameClientExports001", 0x493e5c0, 0x18f0cc0, 0x493e5e0},
    {"libclient.so", "2315addf9eb584bad7baaf02b7b56946d3e41967", "LegacyGameUI001", 0x49ad550, 0x1b90dc0, 0x49ad580},
    {"libclient.so", "2315addf9eb584bad7baaf02b7b56946d3e41967", "Source2Client002", 0x493df20, 0x18f0d80, 0x493df40},
    {"libclient.so", "2315addf9eb584bad7baaf02b7b56946d3e41967", "Source2ClientConfig001", 0x47b1080, 0x13855c0, 0x47b10a0},
    {"libclient.so", "2315addf9eb584bad7baaf02b7b56946d3e41967", "Source2ClientPrediction001", 0x4945390, 0x1974fd0, 0x49453c0},
    {"libclient.so", "2315addf9eb584bad7baaf02b7b56946d3e41967", "Source2ClientUI001", 0x495a3d0, 0x1acbe70, 0x495a400},
    {"libengine2.so", "55c28d07ffa759d7d78237008661d15543c64753", "EngineServiceMgr001", 0xaa94f0, 0x37ec80, 0xaa9520},
    {"libengine2.so", "55c28d07ffa759d7d78237008661d15543c64753", "GameEventSystemClientV001", 0xaa98e0, 0x384e90, 0xaa9a40},
    {"libengine2.so", "55c28d07ffa759d7d78237008661d15543c64753", "GameEventSystemServerV001", 0xaa98c0, 0x384ea0, 0xaa9900},
    {"libengine2.so", "55c28d07ffa759d7d78237008661d15543c64753", "INETSUPPORT_001", 0xd375f0, 0x5aae60, 0xa9f260},
    {"libengine2.so", "55c28d07ffa759d7d78237008661d15543c64753", "Source2EngineToClient001", 0xaf6590, 0x506d60, 0xaf65c0},
    {"libschemasystem.so", "97217485b209326215f4941fe4f2eaf68af4a00a", "SchemaSystem_001", 0xba050, 0x3a0e0, 0xba080},
    {"libinputsystem.so", "92a7f1bce335f2c7beb4f6d2d50862a383ef1ae8", "InputStackSystemVersion001", 0x7fb00, 0x39ab0, 0x7fb20},
    {"libinputsystem.so", "92a7f1bce335f2c7beb4f6d2d50862a383ef1ae8", "InputSystemVersion001", 0x7fc80, 0x3b0e0, 0x7fca0},
    {"libtier0.so", "1e9a7e57e12240462854124c8a2f1de578750e6a", "TestScriptMgr001", 0x4fd150, 0x24acd0, 0x4fd180},
    {"libtier0.so", "1e9a7e57e12240462854124c8a2f1de578750e6a", "VEngineCvar007", 0x4cf3d0, 0x156560, 0x4cf400},
    {"libtier0.so", "1e9a7e57e12240462854124c8a2f1de578750e6a", "VProcessUtils002", 0x4fce50, 0x237270, 0x4fce80},
    {"libtier0.so", "1e9a7e57e12240462854124c8a2f1de578750e6a", "VStringTokenSystem001", 0x504280, 0x279610, 0x5042a0},
    {"libpanorama.so", "313ce182f1f6a0ec6ae93d626621f175a01b4d5e", "PanoramaUIEngine001", 0x6c8220, 0x379ad0, 0x6c8240},
    {"libscenesystem.so", "78715962d7de508fce0c8c81105dfb976ff8ab1d", "RenderingPipelines_001", 0xa4a240, 0x255860, 0xa4a260},
    {"libscenesystem.so", "78715962d7de508fce0c8c81105dfb976ff8ab1d", "SceneUtils_001", 0xa51d40, 0x388440, 0xa51d60},
    {"libmaterialsystem2.so", "0e6f2a1351a39445be54c3b72640ce6862931954", "FontManager_001", 0x1b98d0, 0xd0e60, 0x1b9900},
    {"libmaterialsystem2.so", "0e6f2a1351a39445be54c3b72640ce6862931954", "MaterialUtils_001", 0x1b9720, 0xbd7a0, 0x1b9740},
    {"libmaterialsystem2.so", "0e6f2a1351a39445be54c3b72640ce6862931954", "PostProcessingSystem_001", 0x1badc0, 0xe7d90, 0x1bade0},
    {"libmaterialsystem2.so", "0e6f2a1351a39445be54c3b72640ce6862931954", "TextLayout_001", 0x1bace0, 0xe4f40, 0x1bad00},
    {"libmaterialsystem2.so", "0e6f2a1351a39445be54c3b72640ce6862931954", "VMaterialSystem2_001", 0x1b8b80, 0x6fe50, 0x1b8ba0},
    {"libresourcesystem.so", "a07b08f8022438fca2bc9b78242ec06eed08ac72", "ResourceSystem013", 0xc5cb0, 0x50cd0, 0xc5ce0},
    {"liblocalize.so", "dd95420fca1cbed7bd534b571f1e81123a1347df", "Localize_001", 0xa0aa0, 0x38430, 0xa0ac0},
    {"libmeshsystem.so", "3145683f574872bc74f7a7a2b2a2c25482a4c202", "MeshSystem001", 0x1ed7c0, 0x5a310, 0x1ed7e0},
    {"libfilesystem_stdio.so", "128a4f052317d5dca61e0379fb90a24255f023df", "VAsyncFileSystem2_001", 0x2f9720, 0x11ccf0, 0x2f9760},
    {"libfilesystem_stdio.so", "128a4f052317d5dca61e0379fb90a24255f023df", "VFileSystem017", 0x2f9740, 0x11cce0, 0x2f99a0},
}};
}
namespace linux_interface_data {
struct service_binding { std::string_view module, build_id, name; std::uintptr_t reference_rva, storage_rva, vtable_rva; };
inline constexpr std::array<service_binding, 4> services{{
    {"libengine2.so", "55c28d07ffa759d7d78237008661d15543c64753", "GameResourceServiceClientV001", 0xa7dab0, 0xd38f50, 0xa63fc8},
    {"libengine2.so", "55c28d07ffa759d7d78237008661d15543c64753", "NetworkClientService_001", 0xa7d9d0, 0xd38fb0, 0xa6c260},
    {"libscenesystem.so", "78715962d7de508fce0c8c81105dfb976ff8ab1d", "SceneSystem_002", 0xa22150, 0xae6458, 0xa1cdd0},
    {"libparticles.so", "1c2d6143e8227d1a9b69e5b3bfd672a616c935d4", "ParticleSystemMgr003", 0x7eb010, 0xa1f790, 0x7a6fe8},
}};
}
