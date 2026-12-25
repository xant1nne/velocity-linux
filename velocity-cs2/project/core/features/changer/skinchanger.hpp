#pragma once

namespace features::changer {
	// Applies the configured local inventory overrides using only validated
	// runtime schema fields. The render callback is used because it runs after
	// entity handles are populated and does not require a build-specific hook.
	void update_runtime( );
}
