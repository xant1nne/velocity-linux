
// ================================================================================
// Telegram:
// - Bot: https://t.me/imguisource_bot
// - ImGui Source: https://t.me/ImGui_Source_FIXNEY
// - shit src 🧨: https://t.me/il2cpp_src
// ================================================================================

#pragma once
#include <cstdint>
#include <optional>

namespace features::misc {
	// The coordinator updates the selected clan asynchronously. Keep the old
	// selection until the clear has been observed, including across a toggle.
	class clantag_state {
	public:
		[[nodiscard]] bool needs_poll( bool enabled ) const { return enabled || saved != 0; }
		[[nodiscard]] std::optional<std::uint32_t> update( bool enabled, std::uint32_t current, std::uint64_t now )
		{
			if ( enabled )
			{
				if ( restoring )
				{
					if ( current != saved && now - requested_at < 15000 ) return {};
					restoring = false;
				}
				if ( !current ) { clearing = false; return {}; }
				if ( clearing && current == saved && now - requested_at < 3000 ) return {};
				if ( !clearing || current != saved ) saved = current;
				clearing = true;
				requested_at = now;
				return 0;
			}
			if ( !saved ) return {};
			if ( restoring )
			{
				if ( current ) { saved = 0; restoring = false; return {}; }
				if ( now - requested_at < 3000 ) return {};
				requested_at = now;
				return saved;
			}
			if ( clearing && current == saved )
			{
				// A delayed clear can still arrive after the feature was disabled.
				// Keep the original ID until that response or a manual change.
				return {};
			}
			clearing = false;
			if ( current ) { saved = 0; return {}; } // Respect a manual change.
			restoring = true;
			requested_at = now;
			return saved;
		}
	private:
		std::uint32_t saved{};
		std::uint64_t requested_at{};
		bool clearing{}, restoring{};
	};
}
