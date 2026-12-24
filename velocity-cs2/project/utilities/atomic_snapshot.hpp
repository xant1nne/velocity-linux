
// ================================================================================
// Source provider: @imguisource_bot
// Channel: t.me/ImGui_Source_FIXNEY (ImGui Source)
// Channel: t.me/il2cpp_src (shit src 🧨)
// ================================================================================

#pragma once
#include <array>
#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <type_traits>

// One writer, any number of readers. Every payload word is atomic, so a
// reader that overlaps publication never races with non-atomic storage.
template <class T> class atomic_snapshot {
	static_assert( std::is_trivially_copyable_v<T> );
	static_assert( std::atomic<std::uint64_t>::is_always_lock_free );
	static constexpr std::size_t words = ( sizeof( T ) + 7 ) / 8;
	std::atomic<std::uint64_t> sequence_{};
	std::array<std::atomic<std::uint64_t>, words> data_{};
public:
	void publish( const T& value ) noexcept {
		std::array<std::uint64_t, words> copy{};
		std::memcpy( copy.data(), &value, sizeof value );
		sequence_.fetch_add( 1, std::memory_order_seq_cst );
		for ( std::size_t i = 0; i < words; ++i ) data_[i].store( copy[i], std::memory_order_seq_cst );
		sequence_.fetch_add( 1, std::memory_order_seq_cst );
	}
	[[nodiscard]] std::optional<T> read() const noexcept {
		for ( int attempt = 0; attempt < 3; ++attempt ) {
			const auto before = sequence_.load( std::memory_order_seq_cst );
			if ( !before || ( before & 1 ) ) continue;
			std::array<std::uint64_t, words> copy{};
			for ( std::size_t i = 0; i < words; ++i ) copy[i] = data_[i].load( std::memory_order_seq_cst );
			if ( sequence_.load( std::memory_order_seq_cst ) != before ) continue;
			std::array<std::byte, sizeof(T)> bytes{};
			std::memcpy( bytes.data(), copy.data(), bytes.size() );
			return std::bit_cast<T>( bytes );
		}
		return {};
	}
};
