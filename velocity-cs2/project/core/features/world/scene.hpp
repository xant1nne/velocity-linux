#pragma once
#include <cmath>
namespace features::world {
	inline bool valid_gamma( float value )
	{
		return std::isfinite( value ) && value >= .5f && value <= 5.f;
	}
	void update_scene( );
	void update_surface_settings( );
	void update_fog( );
} // namespace features::world
