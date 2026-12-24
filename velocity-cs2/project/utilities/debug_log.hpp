
// ================================================================================
// Release channel: t.me/ImGui_Source_FIXNEY (ImGui Source)
// Second channel: t.me/il2cpp_src (shit src 🧨)
// Telegram bot: t.me/imguisource_bot
// ================================================================================

#pragma once

#include <cstdarg>
#include <csignal>

namespace velocity::debug {
	// Writes to velocity-debug.log next to the loaded shared object.
	// The logger is deliberately independent of test environment variables.
	void log( const char* format, ... );
	void vlog( const char* format, std::va_list arguments );

	// Installs a minimal signal handler which writes registers and the process
	// map to velocity-crash-<pid>.log before re-raising the signal.
	void install_crash_handlers( );
} // namespace velocity::debug
