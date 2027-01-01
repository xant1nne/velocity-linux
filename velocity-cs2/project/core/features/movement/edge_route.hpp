#pragma once
#include <core/features/movement/air_model.hpp>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <numbers>

namespace features::movement::edge_route {
	constexpr float k_stopped_window = 8.293f;
	constexpr int k_stride = 8;
	constexpr float k_margin = 0.75f;
	constexpr float k_widest = 10.f;
	constexpr int k_halvings = 15;
	constexpr int k_directions = 16;
	constexpr float k_all_ticks = 64.f;
	constexpr float k_tick_f = 1.f / 64.f;
	constexpr float k_deg_to_rad = std::numbers::pi_v<float> / 180.f;

	struct way {
		float x{ 0.f }, y{ 0.f }; // unit 2D push direction
		float amount{ 0.f };      // ticks to push (0 = no movement keys)
		float turn{ 0.f };        // deg/tick (player's own strafe)
		bool duck{ false };
		bool best{ false };       // optimal air-accel angle per tick
	};

	enum class end_kind : std::uint8_t {
		falls = 0,
		lands = 1,
		edge = 2,
		other = 3
	};

	struct outcome {
		end_kind what{ end_kind::falls };
		int tick{ 0 };
		float land_z{ 0.f };
		float velocity_before{ 0.f };
		math::vector3 origin{ };
		math::vector3 velocity{ };
		air_player player{ };
	};

	struct search {
		air_rules air{ };
		air_player start{ };
		contact_trace query{ nullptr };
		std::uintptr_t context{ 0 };
		int ticks{ 48 };
		float min_fall{ 100.f };
		float ref_yaw{ 0.f };
		float fov_deg{ 180.f }; // 180 = full 360° omnidirectional steer
		std::chrono::steady_clock::time_point deadline{ };
		int ways{ 0 };
		int traces{ 0 };
		bool out_of_time{ false };
	};

	[[nodiscard]] inline bool time_left( search& sc ) noexcept
	{
		if ( std::chrono::steady_clock::now( ) < sc.deadline ) return true;
		sc.out_of_time = true;
		return false;
	}

	[[nodiscard]] inline bool within_fov( const search& sc, float dx, float dy ) noexcept
	{
		if ( sc.fov_deg >= 179.5f ) return true;
		const float dir_yaw = std::atan2( dy, dx ) * ( 180.f / std::numbers::pi_v<float> );
		return std::fabs( air_wrap_yaw( dir_yaw - sc.ref_yaw ) ) <= sc.fov_deg;
	}

	[[nodiscard]] inline way after( const way& w ) noexcept
	{
		way out = w;
		out.amount = std::max( w.amount - 1.f, 0.f );
		if ( w.turn != 0.f )
		{
			const float s = std::sin( w.turn * k_deg_to_rad );
			const float c = std::cos( w.turn * k_deg_to_rad );
			out.x = w.x * c - w.y * s;
			out.y = w.x * s + w.y * c;
		}
		return out;
	}

	[[nodiscard]] inline way between( const way& a, const way& b, float part ) noexcept
	{
		way out = a.amount > 0.f ? a : b;
		out.duck = a.duck;
		out.turn = 0.f;
		out.amount = a.amount + ( b.amount - a.amount ) * part;
		if ( a.amount > 0.f && b.amount > 0.f )
		{
			const float from = std::atan2( a.y, a.x );
			float turn = std::atan2( b.y, b.x ) - from;
			while ( turn > std::numbers::pi_v<float> ) turn -= 2.f * std::numbers::pi_v<float>;
			while ( turn < -std::numbers::pi_v<float> ) turn += 2.f * std::numbers::pi_v<float>;
			out.x = std::cos( from + turn * part );
			out.y = std::sin( from + turn * part );
		}
		return out;
	}

	[[nodiscard]] inline bool same_outcome( const outcome& a, const outcome& b ) noexcept
	{
		if ( a.what != b.what ) return false;
		return a.what != end_kind::lands || std::fabs( a.land_z - b.land_z ) < 1.f;
	}

	[[nodiscard]] inline bool open_bracket( const outcome& a, const outcome& b ) noexcept
	{
		if ( same_outcome( a, b ) ) return false;
		const outcome& first = ( a.what == end_kind::falls ) ? b
			: ( b.what == end_kind::falls ) ? a
			: ( a.tick <= b.tick ? a : b );
		return first.what != end_kind::lands || first.player.touched;
	}

	[[nodiscard]] inline bool push_dir( const air_rules& world, const air_player& player, const way& w,
		int tick, float& x, float& y ) noexcept
	{
		x = w.x;
		y = w.y;
		const float done = static_cast<float>( tick - 1 );
		if ( !( w.amount > done + 0.001f ) ) return false;

		if ( w.best )
		{
			const float along = x * player.velocity.x + y * player.velocity.y;
			const float across = -y * player.velocity.x + x * player.velocity.y;
			const float most = world.max_speed * world.air_accelerate * player.friction * k_tick_f;
			const float side = across > 0.f ? -1.f : 1.f;
			const float drift = std::fabs( across );

			float best_val = -1.f, best_c = 1.f, best_s = 0.f;
			static constexpr std::array<float, 13> k_cos{
				1.f, 0.991445f, 0.965926f, 0.923880f, 0.866025f, 0.793353f,
				0.707107f, 0.608761f, 0.5f, 0.382683f, 0.258819f, 0.130526f, 0.05f
			};
			for ( float c : k_cos )
			{
				const float s = std::sqrt( std::max( 0.f, 1.f - c * c ) );
				const float add = std::clamp( world.air_wishspeed - ( along * c - drift * s ), 0.f, most );
				if ( add * c > best_val )
				{
					best_val = add * c;
					best_c = c;
					best_s = s * side;
				}
			}
			const float dx = x, dy = y;
			x = dx * best_c - dy * best_s;
			y = dx * best_s + dy * best_c;
		}
		else if ( w.turn != 0.f && tick > 1 )
		{
			const float rad = w.turn * done * k_deg_to_rad;
			const float s = std::sin( rad ), c = std::cos( rad );
			x = w.x * c - w.y * s;
			y = w.x * s + w.y * c;
		}

		const float part = w.amount - done;
		if ( part < 0.999f )
		{
			const float angle = ( 1.f - part ) * 100.f * k_deg_to_rad;
			const float s = std::sin( angle ), c = std::cos( angle );
			const float dx = x, dy = y;
			x = dx * c - dy * s;
			y = dx * s + dy * c;
		}
		return true;
	}

	inline int free_stretch( search& sc, const air_player& player, const way& w, int tick, air_player* states )
	{
		const int max_steps = std::min( k_stride, sc.ticks - tick + 1 );
		air_player ahead = player;
		for ( int i = 0; i < max_steps; ++i )
		{
			float x = 0.f, y = 0.f;
			const bool pressed = push_dir( sc.air, ahead, w, tick + i, x, y );
			air_free_tick( sc.air, ahead, x, y, pressed ? 1.f : 0.f );
			states[ i ] = ahead;
		}

		for ( int steps = max_steps; steps >= 2; steps /= 2 )
		{
			const math::vector3& from = player.origin;
			const math::vector3& to = states[ steps - 1 ].origin;
			float off_x = 0.f, off_y = 0.f, off_up = 0.f, off_down = 0.f;
			for ( int i = 0; i + 1 < steps; ++i )
			{
				const float part = float( i + 1 ) / float( steps );
				const math::vector3& at = states[ i ].origin;
				off_x = std::max( off_x, std::fabs( at.x - ( from.x + ( to.x - from.x ) * part ) ) );
				off_y = std::max( off_y, std::fabs( at.y - ( from.y + ( to.y - from.y ) * part ) ) );
				const float off = at.z - ( from.z + ( to.z - from.z ) * part );
				off_up = std::max( off_up, off );
				off_down = std::max( off_down, -off );
			}
			if ( steps > 2 && std::max( off_x, off_y ) > k_widest ) continue;

			const math::vector3 mins{ sc.air.mins.x - off_x - k_margin, sc.air.mins.y - off_y - k_margin,
				sc.air.mins.z - 2.f - off_down - k_margin };
			const math::vector3 maxs{ sc.air.maxs.x + off_x + k_margin, sc.air.maxs.y + off_y + k_margin,
				( player.ducked ? 54.f : 72.f ) + off_up + k_margin };
			const auto tr = sc.query( from, to, mins, maxs, sc.context );
			++sc.traces;
			if ( tr && !tr->all_solid && !( tr->fraction < 1.f ) ) return steps;
			if ( !tr || tr->all_solid ) return 0;
		}
		return 0;
	}

	inline outcome run( search& sc, const way& w )
	{
		++sc.ways;
		outcome out{ };
		air_player p = sc.start;
		if ( !air_set_duck( sc.air, p, w.duck, sc.query, sc.context ) )
		{
			out.what = end_kind::other;
			return out;
		}

		air_player states[ k_stride ];
		int exact = 0;

		for ( int tick = 1; tick <= sc.ticks; )
		{
			if ( exact == 0 )
			{
				const int free = free_stretch( sc, p, w, tick, states );
				if ( free > 0 )
				{
					if ( tick == 1 )
					{
						out.origin = states[ 0 ].origin;
						out.velocity = states[ 0 ].velocity;
					}
					p = states[ free - 1 ];
					tick += free;
					continue;
				}
				exact = 2;
			}

			--exact;
			const float before = p.velocity.z;
			float x = 0.f, y = 0.f;
			const bool pressed = push_dir( sc.air, p, w, tick, x, y );
			air_tick( sc.air, p, x, y, pressed ? 1.f : 0.f, sc.query, sc.context );
			++sc.traces;
			if ( tick == 1 )
			{
				out.origin = p.origin;
				out.velocity = p.velocity;
			}

			if ( p.on_ground )
			{
				out.what = end_kind::lands;
				out.tick = tick;
				out.land_z = p.origin.z;
				out.velocity_before = before;
				out.player = p;
				return out;
			}

			const float window = k_stopped_window * ( sc.air.gravity / 800.f );
			if ( before < -sc.min_fall && p.velocity.z >= -window && p.velocity.z <= 0.f )
			{
				out.tick = tick;
				out.velocity_before = before;
				out.land_z = p.origin.z;

				const float stopped = p.velocity.z;
				air_player nxt = p;
				const bool still = push_dir( sc.air, nxt, w, tick + 1, x, y );
				air_tick( sc.air, nxt, x, y, still ? 1.f : 0.f, sc.query, sc.context );
				++sc.traces;
				out.what = nxt.on_ground ? end_kind::lands
					: ( nxt.velocity.z < stopped - 1.f ? end_kind::edge : end_kind::other );
				out.player = p;
				return out;
			}

			if ( p.touched && p.velocity.z > before + 20.f )
			{
				out.what = end_kind::other;
				out.tick = tick;
				out.player = p;
				return out;
			}

			++tick;
		}

		out.player = p;
		out.tick = sc.ticks;
		return out;
	}

	inline bool halve( search& sc, way a, way b, const outcome& out_a, way& out_way, outcome& out_res )
	{
		bool found = false;
		way inside{ };
		for ( int i = 0; i < k_halvings && time_left( sc ); ++i )
		{
			const way mid = between( a, b, 0.5f );
			const outcome res = run( sc, mid );
			if ( res.what == end_kind::edge )
			{
				inside = mid;
				out_res = res;
				found = true;
				break;
			}
			if ( same_outcome( res, out_a ) ) a = mid;
			else b = mid;
		}
		if ( !found ) return false;

		out_way = inside;
		way lo = inside, hi = inside;
		for ( int i = 0; i < 4 && time_left( sc ); ++i )
		{
			const way toward_a = between( a, lo, 0.5f );
			if ( run( sc, toward_a ).what == end_kind::edge ) lo = toward_a;
			else a = toward_a;

			const way toward_b = between( hi, b, 0.5f );
			if ( run( sc, toward_b ).what == end_kind::edge ) hi = toward_b;
			else b = toward_b;
		}
		const way mid = between( lo, hi, 0.5f );
		const outcome res = run( sc, mid );
		if ( res.what == end_kind::edge )
		{
			out_way = mid;
			out_res = res;
		}
		return true;
	}

	inline bool find( search& sc, const way* plain, int count, int first, way& out_way, outcome& out_res )
	{
		outcome base[ 4 ]{ };
		count = std::min( count, 4 );
		for ( int i = 0; i < count; ++i )
		{
			base[ i ] = run( sc, plain[ i ] );
			if ( base[ i ].what == end_kind::edge )
			{
				out_way = plain[ i ];
				out_res = base[ i ];
				return true;
			}
		}

		for ( int p = 0; p < count && time_left( sc ); ++p )
		{
			const way still = plain[ p ];
			if ( still.amount > 0.f ) continue;

			outcome ends[ k_directions ]{ };
			way ways[ k_directions ]{ };
			bool done[ k_directions ]{ };
			static constexpr int k_order[ k_directions ]{ 0, 8, 4, 12, 2, 10, 6, 14, 1, 9, 5, 13, 3, 11, 7, 15 };

			for ( int i = 0; i < k_directions && time_left( sc ); ++i )
			{
				const int k = ( k_order[ i ] + first ) % k_directions;
				const float angle = float( k ) * ( 360.f / float( k_directions ) ) * k_deg_to_rad;
				const float dx = std::cos( angle ), dy = std::sin( angle );
				if ( !within_fov( sc, dx, dy ) ) continue;

				ways[ k ] = still;
				ways[ k ].x = dx;
				ways[ k ].y = dy;
				ways[ k ].amount = k_all_ticks;
				ways[ k ].best = true;
				ends[ k ] = run( sc, ways[ k ] );
				done[ k ] = true;

				if ( ends[ k ].what == end_kind::edge )
				{
					out_way = ways[ k ];
					out_res = ends[ k ];
					return true;
				}
				if ( open_bracket( ends[ k ], base[ p ] ) && halve( sc, still, ways[ k ], base[ p ], out_way, out_res ) )
				{
					return true;
				}
				if ( i == 3 && sc.fov_deg >= 179.5f )
				{
					bool all_same = true;
					for ( int n = 0; n < k_directions; ++n )
						all_same = all_same && ( !done[ n ] || same_outcome( ends[ n ], base[ p ] ) );
					if ( all_same ) break;
				}
			}

			for ( int k = 0; k < k_directions && time_left( sc ); ++k )
			{
				const int nxt = ( k + 1 ) % k_directions;
				if ( done[ k ] && done[ nxt ] && open_bracket( ends[ k ], ends[ nxt ] ) &&
					 halve( sc, ways[ k ], ways[ nxt ], ends[ k ], out_way, out_res ) )
				{
					return true;
				}
			}
		}
		return false;
	}

	inline bool mend( search& sc, const way& was, way& out_way, outcome& out_res )
	{
		const outcome now = run( sc, was );
		if ( now.what == end_kind::edge )
		{
			out_way = was;
			out_res = now;
			return true;
		}
		way from = was;
		from.turn = 0.f;
		for ( float step : { 0.3f, 1.f, 2.5f, 6.f, 16.f } )
		{
			const int dirs = was.amount > 0.f ? 4 : 8;
			for ( int k = 0; k < dirs && time_left( sc ); ++k )
			{
				way other = from;
				if ( was.amount > 0.f )
				{
					if ( k < 2 )
					{
						other.amount = std::clamp( was.amount + ( k == 0 ? step : -step ), 0.f, k_all_ticks );
						if ( other.amount == was.amount ) continue;
					}
					else
					{
						const float ang = std::atan2( was.y, was.x ) +
							( k == 2 ? 1.f : -1.f ) * std::min( step * 9.f, 100.f ) * k_deg_to_rad;
						other.x = std::cos( ang );
						other.y = std::sin( ang );
						if ( !within_fov( sc, other.x, other.y ) ) continue;
					}
				}
				else
				{
					const float ang = float( k ) * 45.f * k_deg_to_rad;
					other.x = std::cos( ang );
					other.y = std::sin( ang );
					if ( !within_fov( sc, other.x, other.y ) ) continue;
					other.best = true;
					other.amount = step;
				}

				const outcome res = run( sc, other );
				if ( res.what == end_kind::edge )
				{
					out_way = other;
					out_res = res;
					return true;
				}
				if ( open_bracket( res, now ) && halve( sc, from, other, now, out_way, out_res ) )
				{
					return true;
				}
			}
		}
		return false;
	}
} // namespace features::movement::edge_route
