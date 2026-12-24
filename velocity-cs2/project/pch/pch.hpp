
// ================================================================================
// ==================================================
//  Bot:     t.me/imguisource_bot
//  Channel: t.me/ImGui_Source_FIXNEY (ImGui Source)
//  Channel: t.me/il2cpp_src (shit src 🧨)
// ==================================================
// ================================================================================

#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <numbers>
#include <optional>
#include <random>
#include <shared_mutex>
#include <span>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>
#include <utilities/memory/memory.hpp>
#define MODULE_EXPORT( name )                                                                                          \
	( []( ) -> std::uintptr_t {                                                                                        \
		static std::atomic<std::uintptr_t> cached{ };                                                                  \
		auto value = cached.load( std::memory_order_acquire );                                                         \
		if ( !value )                                                                                                  \
		{                                                                                                              \
			value = memory::get_module_export( name );                                                                 \
			if ( value )                                                                                               \
				cached.store( value, std::memory_order_release );                                                      \
		}                                                                                                              \
		return value;                                                                                                  \
	}( ) )
