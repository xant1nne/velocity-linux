
// ================================================================================
// Telegram community:
// Bot: @imguisource_bot
// ImGui Source: @ImGui_Source_FIXNEY
// shit src 🧨: @il2cpp_src
// ================================================================================

#include <core/systems/native_bullet_discovery.hpp>
#include <algorithm>
#include <limits>
#include <array>
#include <span>

namespace velocity::game {
	namespace {
		bool executable( const memory::module& module, std::uintptr_t address, std::size_t length )
		{
			return std::any_of( module.segments.begin(), module.segments.end(), [&]( const auto& segment ) {
				return segment.readable && segment.executable && address >= segment.begin && address < segment.end && length <= segment.end-address;
			} );
		}
		std::uintptr_t call_target( const memory::module& module, std::uintptr_t site )
		{
			if ( !executable(module, site, 5) || *reinterpret_cast<const std::uint8_t*>(site) != 0xe8 ) return 0;
			std::int32_t delta{};
			std::memcpy( &delta, reinterpret_cast<const void*>(site+1), sizeof(delta) );
			if ( site > std::numeric_limits<std::uintptr_t>::max()-5 ) return 0;
			const auto next=site+5;
			if ( delta < 0 ) { const auto n=std::uint64_t(-std::int64_t(delta)); return next>=n ? next-n : 0; }
			return next <= std::numeric_limits<std::uintptr_t>::max()-std::uint32_t(delta) ? next+std::uint32_t(delta) : 0;
		}
	}
	std::optional<native_bullet_bindings> discover_native_bullet_candidates( const memory::module& module )
	{
		// Stack-frame allocation is a compiler detail, not part of the trace ABI.
		// Keep validating the accessed wire fields below instead of pinning it.
		const auto create_site = memory::resolve_in_module(module, "48 89 c6 48 89 85 ? ? ? ? e8 ? ? ? ? 41 83 e4 02");
		const auto process_site = memory::resolve_in_module(module, "4c 89 fa e8 ? ? ? ? f3 0f 10 85 ? ? ? ? f3 41 0f 11 47 08");
		if ( !create_site || !process_site ) return {};
		const auto first=create_site+10, second=process_site+3;
		const auto create=call_target(module,first), process=call_target(module,second);
		if ( !create || !process || second<=first || second-first>=0x2000 || !executable(module, create, 32) || !executable(module, process, 32) ) return {};
		const auto prologue=[](std::uintptr_t address, std::size_t size, const char* pattern) {
			return memory::resolve_in_bytes(std::span(reinterpret_cast<const std::byte*>(address),size),pattern,address)==address;
		};
		if (!prologue(create,26,"55 48 89 e5 41 57 49 89 ff 41 56 41 55 41 54 53 48 89 f3 48 81 ec ? ? ? ?") ||
			!prologue(process,27,"55 66 0f ef d2 48 89 e5 41 57 41 56 41 55 41 54 49 89 f4 53 48 81 ec ? ? ? ?")) return {};
		// Check independent instructions that consume the trace/contact ABI.
		// A surviving function prologue alone does not establish that its
		// private data layout remained compatible after an update.
		if (!executable(module,create,0x200) || !executable(module,process,0x400)) return {};
		const auto contains = [](std::uintptr_t addr, std::size_t size, std::span<const std::uint8_t> bytes) {
			const auto* first=reinterpret_cast<const std::uint8_t*>(addr);
			return std::search(first,first+size,bytes.begin(),bytes.end()) != first+size;
		};
		constexpr std::array<std::uint8_t,7> state{0x41,0xc6,0x87,0x18,0x1c,0,0};
		constexpr std::array<std::uint8_t,7> count{0x49,0x63,0x97,0x20,0x1c,0,0};
		constexpr std::array<std::uint8_t,7> entries{0x49,0x8b,0x87,0x28,0x1c,0,0};
		constexpr std::array<std::uint8_t,9> fraction{0xf3,0x41,0x0f,0x11,0x8f,0x10,0x1d,0,0};
		constexpr std::array<std::uint8_t,9> delta{0xf3,0x41,0x0f,0x10,0x8f,0x04,0x1d,0,0};
		const auto contact=memory::resolve_in_bytes(std::span(reinterpret_cast<const std::byte*>(process),std::size_t{0x100}),
			"48 6b c0 38 48 03 47 08 8b 50 ? 49 89 c5 0f b6 48 ?",process);
		const auto hitbox=memory::resolve_in_bytes(std::span(reinterpret_cast<const std::byte*>(process+0x200),std::size_t{0x200}),
			"40 80 fe 01 0f 85 ? ? ? ? 49 8b 45 ? 48 89 85 ? ? ? ? 41 8b 45 ? 66 89 85",process+0x200);
		constexpr std::array<std::uint8_t,5> bullet_tail{0xf3,0x0f,0x10,0x4e,0x0c};
		constexpr std::array<std::uint8_t,4> modulation_flags{0xf6,0x42,0x14,0x01};
		constexpr std::array<std::uint8_t,4> modulation_surface{0x0f,0xb7,0x42,0x10};
		if (!contains(create,0x200,state) || !contains(create,0x200,count) || !contains(create,0x200,entries) ||
			!contains(create,0x200,fraction) || !contains(create,0x200,delta) || !contact || !hitbox ||
			!contains(process,0x100,bullet_tail) || !contains(process,0x100,modulation_flags) || !contains(process,0x100,modulation_surface)) return {};
		const auto handle=*reinterpret_cast<const std::uint8_t*>(contact+10), kind=*reinterpret_cast<const std::uint8_t*>(contact+17), pointer=*reinterpret_cast<const std::uint8_t*>(hitbox+13);
		// The contact stride is still fixed by the verified inline trace ABI.
		if (handle>0x34 || kind>=0x38 || pointer>0x30 || (handle<pointer+8 && handle+4>pointer) ||
			(kind>=pointer && kind<pointer+8) || (kind>=handle && kind<handle+4)) return {};
		return native_bullet_bindings{create,process,first,second,handle,kind,pointer};
	}
}
