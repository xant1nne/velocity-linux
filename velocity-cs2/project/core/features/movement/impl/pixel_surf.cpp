#include <core/features/movement/movement.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace features::movement {
	bool pixel_surf::on_create_move( velocity::game::native_command& command,
									  const velocity::game::command_layout& layout,
									  const velocity::game::command_functions& functions,
									  const contact_path& path,
									  std::uint64_t physical_buttons,
									  contact_trace query,
									  std::uintptr_t context )
	{
		using namespace velocity::game;
		const auto finite = []( const math::vector3& v ) {
			return std::isfinite( v.x ) && std::isfinite( v.y ) && std::isfinite( v.z );
		};
		if ( !command.message.m_base || !query || !finite( path.origin ) || !finite( path.velocity ) ||
			 !finite( path.mins ) || !finite( path.maxs ) ||
			 !std::isfinite( path.gravity ) || path.gravity < 0.0f )
		{
			return false;
		}

		// Track per-pawn continuity so we emit IN_DUCK subtick edges ONLY on transitions
		// (re-flagging changed|=4 every tick glitches crouch in Source 2).
		static std::uintptr_t last_ctx{ 0 };
		static int last_cmd{ -1 };
		static bool we_held_duck{ false };
		static float prev_vz{ 0.0f };
		static math::vector3 cached_wall_normal{ };
		static int wall_ttl{ 0 };

		const bool continuous = ( context == last_ctx && command.number - last_cmd == 1 );
		if ( !continuous )
		{
			we_held_duck = false;
			prev_vz = path.velocity.z;
			wall_ttl = 0;
		}
		last_ctx = context;
		last_cmd = command.number;
		if ( wall_ttl > 0 ) --wall_ttl;

		// User physically jumping off the pixel -> yield immediately
		if ( ( physical_buttons & 2ull ) && we_held_duck )
		{
			we_held_duck = false;
			prev_vz = path.velocity.z;
			return false;
		}

		constexpr float dt = 1.0f / 64.0f;
		const float expected_vz = prev_vz - path.gravity * dt;
		// Mid-air vertical arrest: either vz is near 0 while airborne, or gravity stopped accelerating us down
		const bool vz_arrested =
			( std::abs( path.velocity.z ) <= 9.5f && path.velocity.z <= 2.0f ) ||
			( continuous && path.velocity.z <= 1.0f && prev_vz < -15.0f &&
			  path.velocity.z > expected_vz + path.gravity * dt * 0.65f );
		prev_vz = path.velocity.z;

		// Use crouched hull (54u) for pixel/seam prediction so standing players duck right into the pixel
		const math::vector3 duck_maxs{ path.maxs.x, path.maxs.y, std::min( path.maxs.z, 54.0f ) };

		// 1. Horizontal wall probe (4 cardinals + velocity direction) to detect nearby wall for pixel surf
		bool near_wall = false;
		math::vector3 wall_normal{ };
		{
			const float hspeed = std::hypot( path.velocity.x, path.velocity.y );
			std::array<math::vector3, 5> dirs{ {
				{ 1.0f, 0.0f, 0.0f },
				{ -1.0f, 0.0f, 0.0f },
				{ 0.0f, 1.0f, 0.0f },
				{ 0.0f, -1.0f, 0.0f },
				hspeed > 5.0f ? math::vector3{ path.velocity.x / hspeed, path.velocity.y / hspeed, 0.0f }
							  : math::vector3{ 0.0f, 0.0f, 0.0f }
			} };
			float best_frac = 1.0f;
			for ( const auto& d : dirs )
			{
				if ( d.x == 0.0f && d.y == 0.0f ) continue;
				const math::vector3 probe_end{
					path.origin.x + d.x * 8.0f,
					path.origin.y + d.y * 8.0f,
					path.origin.z
				};
				if ( const auto wtr = query( path.origin, probe_end, path.mins, duck_maxs, context );
					 wtr && !wtr->all_solid && wtr->fraction < best_frac && finite( wtr->normal ) &&
					 std::abs( wtr->normal.z ) < 0.35f )
				{
					best_frac = wtr->fraction;
					wall_normal = wtr->normal;
					near_wall = true;
				}
			}
		}
		if ( near_wall )
		{
			cached_wall_normal = wall_normal;
			wall_ttl = 12;
		}

		// 2. Multi-tick crouched trajectory forecast (up to 14 ticks ahead) to catch pixel seams & surf clips
		bool approaching_pixel = false;
		if ( path.velocity.z <= 40.0f )
		{
			math::vector3 cur = path.origin;
			math::vector3 vel = path.velocity;
			for ( int tick = 0; tick < 14; ++tick )
			{
				vel.z -= path.gravity * dt;
				const math::vector3 next{
					cur.x + vel.x * dt,
					cur.y + vel.y * dt,
					cur.z + vel.z * dt
				};
				const auto tr = query( cur, next, path.mins, duck_maxs, context );
				if ( !tr || tr->all_solid ) break;
				if ( tr->fraction < 1.0f && finite( tr->normal ) )
				{
					// Steep non-standable surf clip/ramp
					if ( tr->normal.z >= 0.005f && tr->normal.z < path.standable_normal )
					{
						approaching_pixel = true;
						break;
					}
					// Flat tiny horizontal seam/ledge next to a vertical wall (classic CS2 pixel surf!)
					if ( tr->normal.z >= path.standable_normal && ( near_wall || wall_ttl > 0 ) )
					{
						// Verify it's a thin ledge/seam rather than open flat ground:
						// probe 4u away from the wall and 8u deeper — if open space exists below, it's a pixel ledge!
						const math::vector3 off_wall{
							cur.x + cached_wall_normal.x * 4.0f,
							cur.y + cached_wall_normal.y * 4.0f,
							cur.z
						};
						const math::vector3 off_down{ off_wall.x, off_wall.y, next.z - 12.0f };
						const auto drop_tr = query( off_wall, off_down, path.mins, duck_maxs, context );
						if ( drop_tr && !drop_tr->all_solid && drop_tr->fraction > tr->fraction + 0.05f )
						{
							approaching_pixel = true;
							break;
						}
					}
					break;
				}
				cur = next;
			}
		}

		// 3. Also engage duck when actively descending right against a vertical wall (allows catching tight 1u seams)
		const bool wall_descending = near_wall && path.velocity.z < -20.0f && path.velocity.z > -650.0f;
		const bool locked_on_pixel = vz_arrested && ( near_wall || wall_ttl > 0 || we_held_duck );

		if ( !locked_on_pixel && !approaching_pixel && !wall_descending )
		{
			we_held_duck = false;
			return false;
		}

		auto& base = *proto::impl_ptr<proto::base_usercmd_pb>( command.message.m_base );
		auto* buttons = command_button_message( base, layout, functions );
		if ( !buttons )
		{
			return false;
		}

		// Clean IN_DUCK (4) hold: emit subtick press ONLY on the initial edge
		const bool already_ducking = we_held_duck || ( ( physical_buttons & 4ull ) != 0 );
		if ( !already_ducking )
		{
			std::array<proto::subtick_move_step, 1> steps{ };
			steps[ 0 ].set_button( 4 );
			steps[ 0 ].set_pressed( true );
			steps[ 0 ].set_when( 0.0f );
			( void )replace_command_steps( base, layout, functions, 4, 0, std::span{ steps.data( ), 1 } );
			command.buttons.changed |= 4;
		}
		we_held_duck = true;

		command.buttons.value = ( command.buttons.value & ~std::uint64_t{ 2 } ) | 4;
		command.buttons.scroll &= ~std::uint64_t{ 4 };
		buttons->set_buttonstate1( command.buttons.value );
		buttons->set_buttonstate2( command.buttons.changed );
		buttons->set_buttonstate3( command.buttons.scroll );
		base.m_has_bits.bits[ 0 ] |= 2;

		// While locked on the pixel, stabilize movement gently into the wall so we stay glued
		if ( locked_on_pixel )
		{
			const bool user_moving = ( physical_buttons & ( 8ull | 16ull | 512ull | 1024ull ) ) != 0;
			if ( !user_moving )
			{
				if ( wall_ttl > 0 && base.m_viewangles )
				{
					const auto* ang = base.m_viewangles;
					if ( ang && std::isfinite( ang->m_y ) )
					{
						const float yaw = ang->m_y * ( std::numbers::pi_v<float> / 180.0f );
						const float cy = std::cos( yaw );
						const float sy = std::sin( yaw );
						// Push gently into wall (-wall_normal)
						const float wx = -cached_wall_normal.x;
						const float wy = -cached_wall_normal.y;
						const float fwd = wx * cy + wy * sy;
						const float left = -wx * sy + wy * cy;
						base.m_forwardmove = std::clamp( fwd * 0.35f, -1.0f, 1.0f );
						base.m_leftmove = std::clamp( left * 0.35f, -1.0f, 1.0f );
					}
					else
					{
						base.m_forwardmove = 0.0f;
						base.m_leftmove = 0.0f;
					}
				}
				else
				{
					base.m_forwardmove = 0.0f;
					base.m_leftmove = 0.0f;
				}
			}
		}

		return true;
	}
} // namespace features::movement
