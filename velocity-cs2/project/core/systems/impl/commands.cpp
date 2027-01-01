#include <core/features/combat/autostop.hpp>
#include <core/rendering/context.hpp>
#include <core/systems/schemas.hpp>
#include <core/systems/commands.hpp>
#include <core/features/misc/shot_logs.hpp>
#include <core/features/misc/straight_throw.hpp>
#include <core/features/misc/trajectory.hpp>
#include <core/systems/command_discovery.hpp>
#include <core/systems/player_discovery.hpp>
#include <core/systems/combat_bindings.hpp>
#include <utilities/addresses/input_data.hpp>
#include <core/systems/events.hpp>
#include <core/systems/prediction.hpp>
#include <core/systems/input.hpp>
#include <core/systems/tracing.hpp>
#include <core/systems/tracing_protocol.hpp>
#include <core/features/movement/movement.hpp>
#include <core/features/movement/movement_feedback.hpp>
#include <core/features/movement/movement_helper.hpp>
#include <core/features/combat/combat.hpp>
#include <core/features/combat/legit.hpp>
#include <core/features/combat/antiaim_logic.hpp>
#include <core/features/combat/antiaim_transaction.hpp>
#include <core/features/combat/antiaim_state.hpp>
#include <core/features/combat/quickpeek_logic.hpp>
#include <core/features/combat/quickpeek_state.hpp>
#include <core/systems/view.hpp>
#include <core/features/esp/player/history_settings.hpp>
#include <core/settings.hpp>
#include <core/systems/command_mutation.hpp>
#include <core/systems/command_checkpoint.hpp>
#include <core/systems/entities.hpp>
#include <core/systems/convars.hpp>
#include <utilities/addresses/runtime_data.hpp>
#include <utilities/addresses/schema_data.hpp>
#include <utilities/hooking/dispatch.hpp>
#include <utilities/hooking/relative_call.hpp>
#include <utilities/debug_log.hpp>
#include <algorithm>
#include <atomic>
#include <SDL3/SDL_mouse.h>
#include <utilities/atomic_snapshot.hpp>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <numbers>
#include <mutex>
#include <execinfo.h>
#include <dlfcn.h>
#include <unistd.h>
#include <signal.h>
#include <ucontext.h>
namespace velocity::game {
	namespace {
		std::atomic<bool> command_bound{};
		command_bindings command_binding;
		std::optional<memory::module> command_module;
		using create_move_fn = void ( * )( std::uintptr_t, int, bool );
		std::atomic<create_move_fn> original{ };
		using restore_input_fn = void ( * )( std::uintptr_t, int );
		std::atomic<restore_input_fn> original_restore{ };
		bool preserve_input_angles{ };
		std::optional<math::vector3> saved_input_angles{ };
		bool silent_hold{ };
		struct strafe_aa_override {
			int sequence{ -1 };
			float aa_yaw{ };
			float selected_yaw{ };
			bool applied{ };
		};
		thread_local strafe_aa_override strafe_aa_state{ };
		thread_local int last_air_strafe_seq{ -1 };
		std::uint64_t silent_owner{};
		std::chrono::steady_clock::time_point silent_started{};
		struct ladder_command {
			std::uintptr_t pawn{ };
			std::uint32_t handle{ };
			int sequence{ -1 };
			bool captured{ };
			math::vector3 movement{ };
		};
		std::array<ladder_command, max_command_ring_size> ladder_commands{ };
		using finalize_command_fn = void ( * )( std::uintptr_t, int, std::uintptr_t );
		std::atomic<finalize_command_fn> original_finalize{ };
		using setup_move_fn = void ( * )( std::uintptr_t, std::uintptr_t, std::uintptr_t );
		std::atomic<setup_move_fn> original_setup{ };
		std::atomic<float> requested_speed{ };
		std::atomic<bool> requested_bhop{ }, requested_fastladder{ }, requested_edgejump{ }, requested_edgestop{ },
			requested_jumpbug{ }, bhop_ready{ }, server_bhop{ };
		std::atomic<unsigned> bhop_generation{ };
		std::atomic<unsigned> requested_edgebug{ }, requested_strafe{ }, strafe_generation{ }, strafe_physics_flags{ };
		std::array<std::atomic<float>, 6> strafe_physics{ };
		std::atomic<float> bhop_gravity{ }, bhop_standable_normal{ }, bhop_spam_penalty{ }, jump_impulse{ };
		std::atomic<unsigned> physics_generation{ };
		std::atomic<bool> physics_ready{ }, quantized_movement{ }, strafe_chain_invalidate{ };
		std::atomic<float> acceleration{ }, friction{ }, stop_speed{ };
		std::atomic<std::uint64_t> context{ };
		std::atomic<bool> movement_schema_ready{};
		std::atomic<bool> requested_straight_throw{};
		std::uint32_t flags{}, move_type{}, movement_services{}, last_impulses{}, cmd_forward{}, cmd_left{};
		std::uint32_t weapon_services{}, active_weapon{}, weapon_data{}, weapon_type{}, runtime_health{}, runtime_life{}, runtime_velocity{};
		std::uint32_t collision{}, collision_mins{}, collision_maxs{}, gravity_scale{}, move_buttons{}, legacy_jump{}, legacy_old_jump{}, duck_amount{}, ducked{}, move_maxspeed{}, move_weapon_maxspeed{}, grenade_pin{}, grenade_throw{};
		struct grenade_action_fields {
			std::uint32_t owner{}, strength{}, speed{};
			[[nodiscard]] bool valid( ) const { return owner && strength && speed; }
		} grenade_action;
		void poll_movement_schema() {
			if (movement_schema_ready.load(std::memory_order_acquire) || !command_module) return;
			static auto retry = std::chrono::steady_clock::time_point{};
			const auto now = std::chrono::steady_clock::now(); if (now < retry) return; retry = now + std::chrono::seconds(1);
			struct field { const char* owner; const char* name; std::uint32_t width; std::uint32_t* out; };
			const field fields[]{
				{"C_BaseEntity","m_fFlags",4,&flags}, {"C_BaseEntity","m_nActualMoveType",1,&move_type},
				{"C_BaseEntity","m_iHealth",4,&runtime_health}, {"C_BaseEntity","m_lifeState",1,&runtime_life},
				{"C_BaseEntity","m_vecAbsVelocity",12,&runtime_velocity}, {"C_BaseEntity","m_flGravityScale",4,&gravity_scale},
				{"C_BasePlayerPawn","m_pMovementServices",8,&movement_services}, {"C_BasePlayerPawn","m_pWeaponServices",8,&weapon_services},
				{"CPlayer_WeaponServices","m_hActiveWeapon",4,&active_weapon}, {"CCSWeaponBaseVData","m_WeaponType",4,&weapon_type},
				{"CPlayer_MovementServices","m_vecLastMovementImpulses",12,&last_impulses}, {"CPlayer_MovementServices","m_flCmdForwardMove",4,&cmd_forward},
				{"CPlayer_MovementServices","m_flCmdLeftMove",4,&cmd_left}, {"CPlayer_MovementServices","m_flMaxspeed",4,&move_maxspeed},
				{"CPlayer_MovementServices","m_nButtons",32,&move_buttons}, {"CCSPlayer_MovementServices","m_LegacyJump",1,&legacy_jump},
				{"CCSPlayerLegacyJump","m_bOldJumpPressed",1,&legacy_old_jump}, {"CCSPlayer_MovementServices","m_flDuckAmount",4,&duck_amount},
				{"CCSPlayer_MovementServices","m_bDucked",1,&ducked},
				{"C_BaseModelEntity","m_Collision",1,&collision}, {"CCollisionProperty","m_vecMins",12,&collision_mins},
				{"CCollisionProperty","m_vecMaxs",12,&collision_maxs}, {"C_BaseCSGrenade","m_bPinPulled",1,&grenade_pin},
				{"C_BaseCSGrenade","m_fThrowTime",4,&grenade_throw}
			};
			std::map<std::string_view, systems::schema_class> classes;
			std::array<std::uint32_t,std::size(fields)> values{};
			for (std::size_t i=0;i<std::size(fields);++i) {
				const auto& f=fields[i]; auto it=classes.find(f.owner);
				if (it==classes.end()) { const auto type=systems::discover_schema_class(*command_module,f.owner); if (!type) return; it=classes.emplace(f.owner,*type).first; }
				const auto value=it->second.fields.find(fnv1a::runtime_hash(f.name));
				if (value==it->second.fields.end() || it->second.size < f.width || value->second > it->second.size-f.width) return;
				values[i]=value->second;
			}
			const auto player=current_player_bindings(); if (!player || !player->vdata) return;
			for (std::size_t i=0;i<std::size(fields);++i) *fields[i].out=values[i];
			weapon_data=player->vdata;
			const auto action_field = [&]( const char* owner, const char* name ) -> std::uint32_t {
				const auto& type = classes.at( owner );
				const auto found = type.fields.find( fnv1a::runtime_hash( name ) );
				return found != type.fields.end( ) && type.size >= 4 && found->second <= type.size - 4
					? found->second : 0;
			};
			grenade_action = { action_field( "C_BaseEntity", "m_hOwnerEntity" ),
							   action_field( "C_BaseCSGrenade", "m_flThrowStrength" ),
							   action_field( "CCSWeaponBaseVData", "m_flThrowVelocity" ) };
			move_weapon_maxspeed = action_field( "CCSWeaponBaseVData", "m_flMaxSpeed" );
			movement_schema_ready.store(true,std::memory_order_release);
		}
		command_layout native_layout( std::uintptr_t base )
		{
			return command_bound.load( std::memory_order_acquire ) && command_binding.base == base ? command_binding.layout : command_layout{};
		}
		command_functions native_functions( std::uintptr_t base )
		{
			return command_bound.load( std::memory_order_acquire ) && command_binding.base == base ? command_binding.protobuf.functions : command_functions{};
		}

		void publish_movement_physics( )
		{
			const auto& source = latest_convars( );
			if ( !source.quantized_movement || !source.acceleration || !source.friction || !source.stop_speed )
			{
				return;
			}
			if ( !std::isfinite( *source.acceleration ) || *source.acceleration <= 0 ||
				 !std::isfinite( *source.friction ) || *source.friction < 0 || !std::isfinite( *source.stop_speed ) ||
				 *source.stop_speed < 0 )
			{
				return;
			}
			static bool initialized = false, previous_quantized = false;
			static float previous_acceleration{ }, previous_friction{ }, previous_stop{ };
			if ( initialized && previous_quantized == *source.quantized_movement &&
				 previous_acceleration == *source.acceleration && previous_friction == *source.friction &&
				 previous_stop == *source.stop_speed )
			{
				return;
			}
			physics_generation.fetch_add( 1, std::memory_order_acq_rel );
			quantized_movement.store( *source.quantized_movement, std::memory_order_relaxed );
			acceleration.store( *source.acceleration, std::memory_order_relaxed );
			friction.store( *source.friction, std::memory_order_relaxed );
			stop_speed.store( *source.stop_speed, std::memory_order_relaxed );
			physics_ready.store( true, std::memory_order_relaxed );
			physics_generation.fetch_add( 1, std::memory_order_release );
			initialized = true;
			previous_quantized = *source.quantized_movement;
			previous_acceleration = *source.acceleration;
			previous_friction = *source.friction;
			previous_stop = *source.stop_speed;
		}
		void publish_bhop_physics( )
		{
			const auto& source = latest_convars( );
			bhop_generation.fetch_add( 1, std::memory_order_acq_rel );
			const bool valid = source.gravity && source.standable_normal && source.jump_spam_penalty &&
							   source.auto_bunnyhopping && *source.gravity >= 0 && *source.gravity <= 100000 &&
							   *source.standable_normal >= 0 && *source.standable_normal <= 1 &&
							   *source.jump_spam_penalty >= 0 && *source.jump_spam_penalty <= 10;
			if ( valid )
			{
				bhop_gravity.store( *source.gravity, std::memory_order_relaxed );
				bhop_standable_normal.store( *source.standable_normal, std::memory_order_relaxed );
				bhop_spam_penalty.store( *source.jump_spam_penalty, std::memory_order_relaxed );
				server_bhop.store( *source.auto_bunnyhopping, std::memory_order_relaxed );
			}
			jump_impulse.store( source.jump_impulse.value_or( NAN ), std::memory_order_relaxed );
			bhop_ready.store( valid, std::memory_order_relaxed );
			bhop_generation.fetch_add( 1, std::memory_order_release );
		}
		void publish_strafe_physics( )
		{
			const auto& source = latest_convars( );
			const bool valid = source.air_acceleration && source.air_max_wishspeed && source.max_speed &&
							   source.stamina_recovery && source.gravity && source.standable_normal &&
							   source.quantized_movement && source.auto_bunnyhopping;
			strafe_generation.fetch_add( 1, std::memory_order_acq_rel );
			unsigned flags = 0;
			if ( valid )
			{
				const std::array values{
					*source.air_acceleration, *source.air_max_wishspeed, *source.max_speed,
					*source.stamina_recovery, *source.gravity,			 *source.standable_normal
				};
				if ( std::all_of( values.begin( ), values.end( ),
								  []( float v ) { return std::isfinite( v ) && v >= 0 && v <= 100000; } ) &&
					 values[ 2 ] > 0 && values[ 5 ] <= 1 )
				{
					for ( std::size_t i = 0; i < values.size( ); ++i )
					{
						strafe_physics[ i ].store( values[ i ], std::memory_order_relaxed );
					}
					flags = 16 | ( *source.quantized_movement ? 1 : 0 ) |
							( source.subtick_movement_angles.value_or( false ) ? 2 : 0 ) |
							( *source.auto_bunnyhopping ? 4 : 0 ) |
							( source.unlimited_bunnyhopping.value_or( false ) ? 8 : 0 ) |
							( source.accelerate_use_weapon_speed.value_or( true ) ? 32 : 0 );
				}
			}
			strafe_physics_flags.store( flags, std::memory_order_relaxed );
			strafe_generation.fetch_add( 1, std::memory_order_release );
		}
		bool apply_bhop( std::uintptr_t client, const entity_record& pawn, native_command& command,
						 const command_frame& frame, std::uint64_t physical_buttons )
		{
			if ( !( physical_buttons & 2 ) ||
				 memory::safe_read<int>( pawn.object + runtime_health ).value_or( 0 ) <= 0 ||
				 memory::safe_read<std::uint8_t>( pawn.object + runtime_life ).value_or( 1 ) !=
					 0 ||
				 memory::safe_read<std::uint8_t>( pawn.object + move_type ) != 2 )
			{
				return false;
			}
			const auto movement = memory::safe_read<std::uintptr_t>( pawn.object + movement_services ).value_or( 0 );
			if ( !movement ||
				 memory::safe_read<std::uintptr_t>( movement ) != command_binding.movement_vtable )
			{
				return false;
			}
			const auto generation = bhop_generation.load( std::memory_order_acquire );
			if ( ( generation & 1 ) || !bhop_ready.load( std::memory_order_relaxed ) )
			{
				return false;
			}
			const features::movement::bhop_physics physics{ bhop_gravity.load( std::memory_order_relaxed ),
															bhop_standable_normal.load( std::memory_order_relaxed ),
															bhop_spam_penalty.load( std::memory_order_relaxed ),
															server_bhop.load( std::memory_order_relaxed ) };
			if ( generation != bhop_generation.load( std::memory_order_acquire ) )
			{
				return false;
			}
			struct cached_bhop_state {
				std::uintptr_t pawn{ };
				std::uint32_t handle{ };
				int sequence{ -1 };
				bool held{ };
				float spam_penalty{ };
				systems::prediction::state pre{ };
			};
			static std::array<cached_bhop_state, max_command_ring_size> states{ };
			static std::uintptr_t last_jump_pawn{ };
			static std::uint32_t last_jump_handle{ };
			static int last_jump_press_seq{ -1 };
			static float last_jump_press_when{ 0.f };
			static bool last_jump_unreleased{ false };
			if ( command.number < 0 )
			{
				return false;
			}
			auto& state = states[ std::size_t( command.number ) % states.size( ) ];
			if ( state.sequence != command.number || state.pawn != pawn.object || state.handle != pawn.handle )
			{
				const auto snapshot = systems::prediction::capture_prestate( pawn.object, movement );
				const auto held = memory::safe_read<command_buttons>(
					movement + move_buttons );
				const auto old_jump = memory::safe_read<std::uint8_t>(
					movement + legacy_jump +
					legacy_old_jump );
				if ( !snapshot || !held || !old_jump || *old_jump > 1 )
				{
					return false;
				}
				const auto since_press = std::int64_t( command.number ) - last_jump_press_seq;
				const bool known_press = !physics.auto_bunnyhopping && last_jump_press_seq >= 0 &&
					last_jump_pawn == pawn.object && last_jump_handle == pawn.handle &&
					since_press > 0;
				const bool prev_unreleased = known_press && since_press == 1 && last_jump_unreleased && ( snapshot->flags & 1u ) != 0;
				float remaining_penalty = 0.f;
				if ( known_press )
				{
					remaining_penalty = std::max( 0.f, physics.spam_penalty -
						( float( since_press ) - last_jump_press_when ) * ( 1.f / 64.f ) );
				}
				else if ( *old_jump != 0 )
				{
					remaining_penalty = physics.spam_penalty;
				}
				auto effective_pre = *snapshot;
				if ( command.number > 0 && !( effective_pre.flags & 1u ) )
				{
					const auto& previous = states[ std::size_t( command.number - 1 ) % states.size( ) ];
					if ( previous.sequence == command.number - 1 && previous.pawn == pawn.object &&
						 previous.handle == pawn.handle && !( previous.pre.flags & 1u ) )
					{
						const float g_scale = memory::safe_read<float>( pawn.object + gravity_scale ).value_or( 1.f );
						const float eff_g = ( std::isfinite( g_scale ) && g_scale > 0.f ) ? ( physics.gravity * g_scale ) : physics.gravity;
						constexpr float tick = cstypes::tick_interval;
						const float projected_z = previous.pre.networked_origin.z + previous.pre.networked_velocity.z * tick -
							.5f * eff_g * tick * tick;
						const float ahead = effective_pre.networked_origin.z - projected_z;
						const float velocity_change = previous.pre.networked_velocity.z - effective_pre.networked_velocity.z;
						if ( std::abs( velocity_change - eff_g * tick ) < .05f && ahead > 0.f && ahead < 6.f )
						{
							effective_pre.networked_origin.z = projected_z;
						}
						else if ( velocity_change == 0.f && std::abs( previous.pre.networked_origin.z - effective_pre.networked_origin.z ) < 6.f )
						{
							effective_pre.networked_origin = previous.pre.networked_origin + effective_pre.networked_velocity * tick;
							effective_pre.networked_origin.z = projected_z;
							effective_pre.networked_velocity.z -= eff_g * tick;
						}
					}
				}
				state = { pawn.object, pawn.handle, command.number,
						  ( held->value & 2 ) != 0 || *old_jump != 0 || prev_unreleased, remaining_penalty, effective_pre };
			}
			const auto* pre = &state.pre;
			auto effective_physics = physics;
			effective_physics.spam_penalty = state.spam_penalty;
			const features::movement::bhop_schema bhop_fields{movement_services,collision,collision_mins,collision_maxs,duck_amount,gravity_scale};
			if ( !features::movement::bhop::on_create_move( command, native_layout( client ),
															native_functions( client ), *pre, pawn.object, movement,
															physical_buttons, effective_physics, state.held, &bhop_fields ) )
			{
				return false;
			}
			auto& base = *proto::impl_ptr<proto::base_usercmd_pb>( command.message.m_base );
			std::optional<float> pressed_when;
			bool final_pressed = false;
			if ( !physics.auto_bunnyhopping && repeated_valid( base.m_subtick_moves ) )
			{
				for ( int i = 0; i < base.m_subtick_moves.m_current_size; ++i )
				{
					const auto* step =
						proto::impl_ptr<proto::subtick_move_step>( base.m_subtick_moves.m_rep->elements[ i ] );
					if ( ( step->m_has_bits.bits[ 0 ] & 1 ) && ( step->m_button & 2 ) )
					{
						if ( step->m_pressed )
						{
							pressed_when = step->m_when;
						}
						final_pressed = step->m_pressed;
					}
				}
			}
			auto outgoing = frame;
			outgoing.protobuf_buttons = command.buttons.value;
			outgoing.protobuf_changed = command.buttons.changed;
			outgoing.protobuf_scroll = command.buttons.scroll;
			if ( !assign_command_crc( base, outgoing, native_functions( client ) ) )
			{
				return false;
			}
			reinterpret_cast<std::size_t ( * )( std::uintptr_t )>( command_binding.command_size )(
				reinterpret_cast<std::uintptr_t>( &command ) + proto::message_impl_offset );
			if ( pressed_when && ( last_jump_pawn != pawn.object || last_jump_handle != pawn.handle ||
				command.number >= last_jump_press_seq ) )
			{
				last_jump_pawn = pawn.object;
				last_jump_handle = pawn.handle;
				last_jump_press_seq = command.number;
				last_jump_press_when = *pressed_when;
				last_jump_unreleased = final_pressed;
				strafe_chain_invalidate.store( true, std::memory_order_release );
			}
			static auto next_bhop_report = std::chrono::steady_clock::time_point{};
			const auto now = std::chrono::steady_clock::now();
			if ( now >= next_bhop_report )
			{
				next_bhop_report = now + std::chrono::seconds(1);
				velocity::debug::log("[movement] bhop_plan command=%d ground=%d held=%d remaining=%.6f press=%.6f auto=%d",
					command.number, int((pre->flags & 1u) != 0), int(state.held), state.spam_penalty,
					pressed_when.value_or(-1.f), int(physics.auto_bunnyhopping));
			}
						return true;
		}

		bool apply_fall_assist( std::uintptr_t client, const entity_record& pawn, native_command& command, const command_frame& frame, std::uint64_t physical_buttons, unsigned edge, bool* preparing_jumpbug = nullptr, std::optional<float>* jumpbug_release_when = nullptr )
		{
			if (preparing_jumpbug) *preparing_jumpbug = false;
			if (jumpbug_release_when) jumpbug_release_when->reset();
			bool prepared_jumpbug = false;
			std::optional<float> release_when;

			if ( command.number < 0 ||
				 memory::safe_read<int>( pawn.object + runtime_health ).value_or( 0 ) <= 0 ||
				 memory::safe_read<std::uint8_t>( pawn.object + runtime_life ) != 0 ||
				 memory::safe_read<std::uint8_t>( pawn.object + move_type ) != 2 )
			{
				return false;
			}

			const auto hulls = systems::prediction::movement_hulls( );
			if ( !hulls ) return false;
			const auto movement = memory::safe_read<std::uintptr_t>( pawn.object + movement_services ).value_or( 0 );
			if ( !movement ||
				 memory::safe_read<std::uintptr_t>( movement ) != command_binding.movement_vtable )
			{
				return false;
			}

			const auto generation = bhop_generation.load( std::memory_order_acquire );
			const auto gravity = bhop_gravity.load( std::memory_order_relaxed );
			const auto normal = bhop_standable_normal.load( std::memory_order_relaxed );
			const auto impulse = jump_impulse.load( std::memory_order_relaxed );
			if ( ( generation & 1 ) || !bhop_ready.load( std::memory_order_relaxed ) ||
				 generation != bhop_generation.load( std::memory_order_acquire ) )
			{
				return false;
			}
			struct cached_fall_state {
				std::uintptr_t pawn{ };
				std::uint32_t handle{ };
				int sequence{ -1 };
				std::uint64_t held{ };
				float duck{ }, stamina{ };
				std::optional<float> duck_speed;
				bool crouched{ };
				math::vector3 setup_impulses{ };
				math::vector3 last_movement_impulses{ };
				features::movement::contact_path path{ };
			};
			static thread_local auto states_ptr = std::make_unique<std::array<cached_fall_state, max_command_ring_size>>( );
			auto& states = *states_ptr;
			auto& state = states[ std::size_t( command.number ) % states.size( ) ];
			if ( state.sequence != command.number || state.pawn != pawn.object || state.handle != pawn.handle )
			{

				const auto pre = systems::prediction::capture_prestate( pawn.object, movement );

				const auto crouched = memory::safe_read<std::uint8_t>( movement + ducked );
				const auto hull = crouched && *crouched ? hulls->ducked : hulls->standing;
				const auto mins = crouched && *crouched <= 1 ? std::optional{ hull.mins } : std::nullopt;
				const auto maxs = crouched && *crouched <= 1 ? std::optional{ hull.maxs } : std::nullopt;
				const auto scale = memory::safe_read<float>(
					pawn.object + gravity_scale );
				const auto held = memory::safe_read<command_buttons>(
					movement + move_buttons );
				const auto duck = memory::safe_read<float>(
					movement + duck_amount );

				if ( !pre || ( pre->flags & 1 ) || !mins || !maxs || !scale || !held || !duck ||
					 !std::isfinite( *duck ) || *duck < 0 || *duck > 1 )
				{
					if ( edge == 0xffffffffu )
					{
						static auto next_ps_gate_log = std::chrono::steady_clock::time_point{ };
						const auto now = std::chrono::steady_clock::now( );
						if ( now >= next_ps_gate_log )
						{
							next_ps_gate_log = now + std::chrono::seconds( 1 );
							velocity::debug::log( "[pixelsurf] cmd=%d gate_skip pre=%d ground=%d mins=%d scale=%d held=%d duck=%d",
								command.number, int( bool( pre ) ), pre ? int( ( pre->flags & 1 ) != 0 ) : -1,
								int( bool( mins ) ), int( bool( scale ) ), int( bool( held ) ), int( bool( duck ) ) );
						}
					}
					return false;
				}
				std::optional<float> duck_speed;
				if (!edge) {
					const auto offset = systems::schemas::try_lookup("CCSPlayer_MovementServices", fnv1a::runtime_hash("m_flDuckSpeed"));
					if (offset) duck_speed = memory::safe_read<float>(movement + *offset);
				}
				const math::vector3 validate_imp = pre->last_movement_impulses;
				const math::vector3 setup_imp = pre->has_setup_impulses ? pre->setup_impulses : validate_imp;
				state = { pawn.object,
						  pawn.handle,
						  command.number,
						  held->value,
						  *duck, pre->stamina, duck_speed, *crouched != 0,
						  setup_imp, validate_imp,
						  { pre->networked_origin, pre->networked_velocity, *mins, *maxs, gravity * *scale, normal } };
			}

			command_checkpoint checkpoint(command);
			if (!checkpoint.ready()) return false;
			const auto functions = native_functions( client );
			bool applied = false;
			if ( edge == 0xffffffffu )
			{
				auto surf_path = state.path;
				if ( command.number > 0 )
				{
					const auto& previous = states[ std::size_t( command.number - 1 ) % states.size( ) ];
					if ( previous.sequence == command.number - 1 && previous.pawn == pawn.object &&
						 previous.handle == pawn.handle && previous.duck == state.duck )
					{
						constexpr float tick = cstypes::tick_interval;
						const auto projected_z = previous.path.origin.z + previous.path.velocity.z * tick -
							.5f * surf_path.gravity * tick * tick;
						const auto ahead = surf_path.origin.z - projected_z;
						const auto velocity_change = previous.path.velocity.z - surf_path.velocity.z;
						if ( std::abs( velocity_change - surf_path.gravity * tick ) < .05f && ahead > 0.f && ahead < 6.f )
						{
							surf_path.origin.z = projected_z;
						}
						else if ( velocity_change == 0.f && previous.path.velocity.z < -30.f &&
								  std::abs( previous.path.origin.z - surf_path.origin.z ) < 6.f )
						{
							// Only project stale free-fall frames; while riding a pixel ledge
							// vz is legitimately constant (~-6.25) and must never be pushed down.
							surf_path.origin = previous.path.origin + surf_path.velocity * tick;
							surf_path.origin.z = projected_z;
							surf_path.velocity.z -= surf_path.gravity * tick;
						}
					}
				}
				applied = features::movement::pixel_surf::on_create_move(
					command, native_layout( client ), functions, surf_path, physical_buttons, trace_player_bbox,
					pawn.object, state.setup_impulses, state.last_movement_impulses );
			}
			else if ( edge == 0xfffffffeu )
			{
				applied = features::movement::texturebug::on_create_move(
					command, native_layout( client ), functions, state.path, physical_buttons, trace_player_bbox,
					pawn.object, state.setup_impulses, state.last_movement_impulses );
			}
			else if ( edge == 0xfffffffdu )
			{
				applied = features::movement::risebug::on_create_move(
					command, native_layout( client ), functions, state.path, physical_buttons, trace_player_bbox,
					pawn.object, state.setup_impulses, state.last_movement_impulses );
			}
			else if ( edge == 0xfffffffcu )
			{
				applied = features::movement::head_surf::on_create_move(
					command, native_layout( client ), functions, state.path, physical_buttons, trace_player_bbox,
					pawn.object, state.setup_impulses, state.last_movement_impulses );
			}
			else if ( edge )
			{
				auto path = state.path;
				if ( !settings::g_movement.edgebug_steer.value && ( physical_buttons & 4 ) && state.duck > 0 )
				{
					path.origin.z -= ( hulls->standing.maxs.z - path.maxs.z ) * .5f;
					path.maxs = hulls->standing.maxs;
				}
				applied = features::movement::edgebug::on_create_move(
					command, native_layout( client ), functions, path, ( edge >> 1 ) & 7, ( edge >> 4 ) & 7,
					( edge & 0x80 ) != 0, physical_buttons, trace_player_bbox, pawn.object,
					state.setup_impulses, state.last_movement_impulses );
			}
			else
			{
				auto standing = state.path;
				if ( command.number > 0 )
				{
					const auto& previous = states[std::size_t(command.number - 1) % states.size()];
					if ( previous.sequence == command.number - 1 && previous.pawn == pawn.object &&
						 previous.handle == pawn.handle && previous.duck == state.duck )
					{
						constexpr float tick = cstypes::tick_interval;
						const auto projected_z = previous.path.origin.z + previous.path.velocity.z * tick -
							.5f * standing.gravity * tick * tick;
						const auto ahead = standing.origin.z - projected_z;
						const auto velocity_change = previous.path.velocity.z - standing.velocity.z;
						if ( std::abs(velocity_change - standing.gravity * tick) < .05f && ahead > 0.f && ahead < 6.f )
						{
							standing.origin.z = projected_z;
						}
						else if ( velocity_change == 0.f && std::abs(previous.path.origin.z - standing.origin.z) < 6.f )
						{
							standing.origin = previous.path.origin + standing.velocity * tick;
							standing.origin.z = projected_z;
							standing.velocity.z -= standing.gravity * tick;
						}
					}
				}
				if ( ( state.crouched || state.duck > 0.f ) && standing.maxs.z < hulls->standing.maxs.z )
				{
					standing.origin.z -= (hulls->standing.maxs.z - standing.maxs.z) * .5f;
					standing.maxs = hulls->standing.maxs;
				}
				// If not crouched yet and engine duck_speed cannot pay the -2.0 crouch-edge
				// penalty (requires >= 1.5 after edge), air crouch is rejected by the engine;
				// skip jumpbug so bhop handles the landing without a ground stop.
				const bool duck_fatigued = !state.crouched && !(physical_buttons & 4) &&
					state.duck_speed && *state.duck_speed < 3.5f;
				const auto layout = native_layout(client);
				if (!duck_fatigued) {
					applied = features::movement::jumpbug::on_create_move(command, layout, functions, standing,
						impulse, physical_buttons, trace_player_bbox, pawn.object, state.crouched);
				}
				if (applied) {
					std::optional<features::movement::jumpbug_resource_prediction> forecast;
					const auto convars = latest_convars();
					const auto* emitted_base = proto::impl_ptr<proto::base_usercmd_pb>(command.message.m_base);
					for (int i = 0; i < emitted_base->m_subtick_moves.m_current_size; ++i) {
						const auto* step = proto::impl_ptr<proto::subtick_move_step>(emitted_base->m_subtick_moves.m_rep->elements[i]);
						if ((step->m_has_bits.bits[0] & 7u) == 7u && (step->m_button & 2) && step->m_pressed) {
							release_when = step->m_when;
							if (state.duck_speed && convars.stamina_recovery && convars.stamina_maximum &&
								convars.stamina_jump_cost && convars.stamina_land_cost) {
								const features::movement::jumpbug_resources resources{
									{state.stamina, *state.duck_speed, (state.held & 4) != 0, state.crouched},
									{*convars.stamina_recovery, *convars.stamina_maximum, *convars.stamina_jump_cost, *convars.stamina_land_cost}};
								forecast = features::movement::predict_jumpbug_resources(resources, step->m_when, impulse, (physical_buttons & 4) != 0);
							}
							break;
						}
					}
					velocity::debug::log("[movement] jumpbug_plan command=%d stamina=%.3f duck=%.3f crouched=%d held_duck=%d vz=%.3f duck_speed=%.3f forecast=%d end_stamina=%.3f",
						command.number, state.stamina, state.duck, int(state.crouched), int((state.held & 4) != 0), standing.velocity.z,
						state.duck_speed.value_or(NAN), int(forecast.has_value()), forecast ? forecast->end.stamina : NAN);
				}
				if ( !applied && !duck_fatigued )
				{
					applied = features::movement::jumpbug::prepare_crouch(command, layout, functions, standing,
						impulse, physical_buttons, state.held, trace_player_bbox, pawn.object);
					prepared_jumpbug = applied;
				}
			}
			if ( !applied )
			{
				return false;
			}
			auto& base = *proto::impl_ptr<proto::base_usercmd_pb>( command.message.m_base );
			auto outgoing = frame;
			const bool steered_tech = ( edge >= 0xfffffffcu ) || ( edge != 0 && settings::g_movement.edgebug_steer.value );
			if ( steered_tech )
			{
				outgoing.forward = base.m_forwardmove;
				outgoing.left = base.m_leftmove;
				if ( const auto* va = base.viewangles( ); va && std::isfinite( va->y( ) ) )
				{
					outgoing.angles.y = va->y( );
					const bool allow_yaw_turn = ( edge != 0 && edge < 0xfffffffcu && settings::g_movement.edgebug_yaw_assist.value );
					if ( !allow_yaw_turn && std::abs( va->y( ) - frame.angles.y ) > 1e-4f )
					{
						preserve_input_angles = true;
					}
				}
			}
			outgoing.protobuf_buttons = command.buttons.value;
			outgoing.protobuf_changed = command.buttons.changed;
			outgoing.protobuf_scroll = command.buttons.scroll;

			if ( !assign_command_crc( base, outgoing, functions ) )
			{
				return false;
			}
			checkpoint.commit();
			if (preparing_jumpbug) *preparing_jumpbug = prepared_jumpbug;
			if (jumpbug_release_when) *jumpbug_release_when = release_when;
			if (release_when || steered_tech) strafe_chain_invalidate.store(true, std::memory_order_release);
			reinterpret_cast<std::size_t ( * )( std::uintptr_t )>( command_binding.command_size )(
				reinterpret_cast<std::uintptr_t>( &command ) + proto::message_impl_offset );

			return true;
		}
		void ensure_shared_combat_updated( std::uint64_t owner_id, int seq )
		{
			static thread_local std::uint64_t last_owner{ };
			static thread_local int last_seq{ -1 };
			if ( !combat_bindings_ready( ) )
			{
				return;
			}
			if ( last_owner != owner_id || last_seq != seq )
			{
				last_owner = owner_id;
				last_seq = seq;
				features::combat::g_shared.update( );
			}
		}
		std::optional<features::combat::antiaim_logic::result> antiaim_direction( const math::vector3&, const local_player&, const entity_record&, const entity_view&, const player_esp_layout& );
		void apply_strafe( std::uintptr_t client, const entity_view& entities, const entity_record& pawn,
						   native_command& command, const command_frame& frame, std::uint64_t physical_buttons,
						   unsigned options, std::optional<float> jumpbug_release = std::nullopt )
		{
			strafe_aa_state = { };
			last_air_strafe_seq = -1;
			if ( command.number < 0 ||
				 memory::safe_read<int>( pawn.object + runtime_health ).value_or( 0 ) <= 0 ||
				 memory::safe_read<std::uint8_t>( pawn.object + runtime_life ) != 0 ||
				 memory::safe_read<std::uint8_t>( pawn.object + move_type ) != 2 )
			{
				return;
			}
			const auto movement = memory::safe_read<std::uintptr_t>( pawn.object + movement_services ).value_or( 0 );
			if ( !movement ||
				 memory::safe_read<std::uintptr_t>( movement ) != command_binding.movement_vtable )
			{
				return;
			}
			struct cached_strafe {
				std::uintptr_t pawn{ };
				std::uint32_t handle{ };
				int sequence{ -1 };
				unsigned policy{ };
				bool fixed_antiaim{ };
				float aa_yaw{ };
				std::optional<features::movement::strafe_plan> plan;
			};
			struct pending_strafe_chain {
				std::uintptr_t pawn{ };
				std::uint32_t handle{ };
				int sequence{ -1 };
				int chain_depth{ };
				std::uint32_t raw_flags{ };
				math::vector3 raw_vel{ }, raw_imp{ };
				float raw_stamina{ };
				math::vector3 pred_vel{ }, pred_imp{ };
				std::uint64_t pred_buttons{ };
			};
			static std::array<cached_strafe, max_command_ring_size> cache{ };
			static pending_strafe_chain pending{ };
			static features::movement::airstrafe strafer;
			static std::uintptr_t owner{ };
			static std::uint32_t owner_handle{ };
			auto& saved = cache[ std::size_t( command.number ) % cache.size( ) ];
			const bool cached =
				saved.pawn == pawn.object && saved.handle == pawn.handle && saved.sequence == command.number;
			auto next_strafer = strafer;
			std::optional<features::movement::strafe_plan> plan;
			unsigned mode = cached ? saved.policy : 0;
			bool fixed_aa = cached ? saved.fixed_antiaim : false;
			float aa_yaw = cached ? saved.aa_yaw : 0.f;
			bool chained = false;
			bool contacted = false;
			systems::prediction::state raw_pre{ };
			systems::prediction::state effective_pre{ };
			if ( cached )
			{
				plan = saved.plan;
			}
			else
			{
				const auto generation = strafe_generation.load( std::memory_order_acquire );
				const auto policy = strafe_physics_flags.load( std::memory_order_relaxed );
				mode = policy & 3;
				if ( ( generation & 1 ) || !( policy & 16 ) )
				{
					return;
				}
				std::array<float, 6> physics;
				for ( std::size_t i = 0; i < physics.size( ); ++i )
				{
					physics[ i ] = strafe_physics[ i ].load( std::memory_order_relaxed );
				}
				if ( generation != strafe_generation.load( std::memory_order_acquire ) )
				{
					return;
				}
				const auto pre = systems::prediction::capture_prestate( pawn.object, movement );
				if ( !pre || ( pre->flags & 1 ) )
				{
					pending = { };
					if ( pre && ( pre->flags & 1 ) )
					{
						// Cache ground ticks as no-strafe so a post-RunCommand replay after
						// autobhop takeoff cannot overwrite the ground tick with air subticks.
						saved = { pawn.object, pawn.handle, command.number, mode, false, 0.f, std::nullopt };
					}
					return;
				}
				if ( strafe_chain_invalidate.exchange( false, std::memory_order_acq_rel ) )
				{
					pending = { };
				}
				raw_pre = *pre;
				effective_pre = *pre;
				if ( pending.pawn == pawn.object && pending.handle == pawn.handle &&
					 command.number > pending.sequence && command.number - pending.sequence <= 8 &&
					 pre->flags == pending.raw_flags &&
					 ( pre->networked_velocity - pending.raw_vel ).length_sqr( ) < 0.0001f &&
					 ( pre->last_movement_impulses - pending.raw_imp ).length_sqr( ) < 0.0001f &&
					 std::abs( pre->stamina - pending.raw_stamina ) < 0.001f )
				{
					chained = true;
					effective_pre.networked_velocity.x = pending.pred_vel.x;
					effective_pre.networked_velocity.y = pending.pred_vel.y;
					effective_pre.networked_velocity.z =
						pre->networked_velocity.z - float( pending.chain_depth ) * physics[ 4 ] * ( 1.f / 64.f );
					effective_pre.stamina =
						std::fmax( 0.f, pre->stamina - float( pending.chain_depth ) * physics[ 3 ] * ( 1.f / 64.f ) );
					effective_pre.last_movement_impulses = pending.pred_imp;
					effective_pre.setup_impulses = {
						( pending.pred_buttons & 0x18ULL ) != 0 ? pending.pred_imp.x : 0.f,
						( pending.pred_buttons & 0x600ULL ) != 0 ? pending.pred_imp.y : 0.f,
						0.f };
					effective_pre.has_setup_impulses = true;
				}
				const auto input =
					memory::safe_read<std::uintptr_t>( command_binding.input.storage ).value_or( 0 );
				auto physical = systems::input::capture_movement_frame(
					input, frame,
					command_binding.input.layout );
				if ( !physical )
				{
					return;
				}
				if ( silent_hold && saved_input_angles )
				{
					physical->angles = *saved_input_angles;
				}
				const auto maxspeed = move_maxspeed;
				const auto pin = grenade_pin;
				const auto throw_time = grenade_throw;

				auto max_speed = memory::safe_read<float>( movement + maxspeed ).value_or( 0 );
				if ( !std::isfinite( max_speed ) || max_speed <= 0 )
				{
					return;
				}
				features::movement::strafe_context ctx;
				ctx.pre = effective_pre;
				ctx.physical_angles = physical->angles;
				const auto native_held=command_binding.held_buttons ? memory::safe_read<std::uint64_t>(input+command_binding.held_buttons) : std::nullopt;
				const bool using_object=((native_held.value_or(0) | command.buttons.value) & cstypes::command_buttons::in_use)!=0;
				ctx.command_angles = using_object ? physical->angles : frame.angles;
				ctx.forward = frame.desired_forward;
				ctx.left = frame.desired_left;
				ctx.buttons = physical_buttons | (using_object ? cstypes::command_buttons::in_use : 0);
				ctx.firing = ( ctx.buttons & ( cstypes::command_buttons::in_attack |
															 cstypes::command_buttons::in_second_attack ) ) != 0;
				ctx.max_speed = std::fmin( max_speed, physics[ 2 ] );
				ctx.air_acceleration = physics[ 0 ];
				ctx.air_max_wishspeed = physics[ 1 ];
				ctx.stamina_recovery = physics[ 3 ];
				ctx.gravity = physics[ 4 ];
				const auto duck_fraction=memory::safe_read<float>(movement+duck_amount);
				if (!duck_fraction || !std::isfinite(*duck_fraction) || *duck_fraction<0.f || *duck_fraction>1.f) return;
				ctx.duck_amount=*duck_fraction;
				ctx.airstrafe_enabled = ( options & 1 ) != 0;
				ctx.fully_directional = ( options & 4 ) != 0;
				ctx.quantized = ( policy & 1 ) != 0;
				ctx.subtick_angles = ( policy & 2 ) != 0;
				ctx.auto_bunnyhopping = ( policy & 4 ) != 0;
				ctx.unlimited_bunnyhopping = ( policy & 8 ) != 0;
				ctx.accelerate_use_weapon_speed = ( policy & 32 ) != 0;
				const features::movement::bhop_schema bhop_fields{movement_services,collision,collision_mins,collision_maxs,duck_amount,gravity_scale};
				ctx.contact = features::movement::bhop::contact(
					pawn.object, movement, effective_pre, ( physical_buttons & 4 ) != 0, physics[ 4 ], physics[ 5 ], &bhop_fields );
				if ( ctx.contact && chained )
				{
					// Free-flight chaining cannot carry velocity through a newly detected plane.
					ctx.pre = raw_pre;
					effective_pre = raw_pre;
					chained = false;
					pending = {};
					ctx.contact = features::movement::bhop::contact(
						pawn.object, movement, raw_pre, ( physical_buttons & 4 ) != 0, physics[ 4 ], physics[ 5 ], &bhop_fields );
				}
				if ( jumpbug_release )
				{
					const float jb_frac = std::clamp( *jumpbug_release, 0.f, 1.f );
					if ( !ctx.contact )
					{
						ctx.contact = features::movement::movement_contact{
							jb_frac,
							{ 0.f, 0.f, 1.f },
							{ effective_pre.networked_velocity.x, effective_pre.networked_velocity.y, 0.f },
							false,
							true };
					}
					else if ( !ctx.contact->sliding_uphill )
					{
						ctx.contact->fraction = std::min( ctx.contact->fraction, jb_frac );
					}
				}
				contacted = ctx.contact.has_value();
				const auto weapons = memory::safe_read<std::uintptr_t>( pawn.object + weapon_services ).value_or( 0 );
				const auto weapon =
					weapons ? entities.by_handle(
								  memory::safe_read<std::uint32_t>( weapons + active_weapon ).value_or( 0xffffffff ) )
							: std::nullopt;
				if ( weapon )
				{
					const auto data = memory::safe_read<std::uintptr_t>( weapon->object + weapon_data ).value_or( 0 );
					if ( data && move_weapon_maxspeed && ctx.accelerate_use_weapon_speed )
					{
						const auto weapon_speed = memory::safe_read<float>( data + move_weapon_maxspeed ).value_or( 0.f );
						if ( std::isfinite( weapon_speed ) && weapon_speed > 1.f && weapon_speed < 1000.f )
						{
							ctx.max_speed = std::fmin( ctx.max_speed, weapon_speed );
						}
					}
					ctx.grenade = data && memory::safe_read<std::uint32_t>( data + weapon_type ) == 9;
					if ( ctx.grenade )
					{
						const auto pulled = memory::safe_read<std::uint8_t>( weapon->object + pin );
						const auto time = memory::safe_read<float>( weapon->object + throw_time );
						if ( !pulled || *pulled > 1 || !time || !std::isfinite( *time ) )
						{
							return;
						}
						ctx.throwing = ( *pulled && !( physical_buttons & 0x801 ) ) || *time > 0;
						auto& base = *proto::impl_ptr<proto::base_usercmd_pb>( command.message.m_base );
						for ( int i = 0; i < base.m_subtick_moves.m_current_size; ++i )
						{
							const auto* step =
								proto::impl_ptr<proto::subtick_move_step>( base.m_subtick_moves.m_rep->elements[ i ] );
							if ( ( step->m_has_bits.bits[ 0 ] & 1 ) && ( step->m_button & 0x801 ) && !step->m_pressed )
							{
								ctx.throwing = true;
							}
						}
					}
				}
				const auto attacks = ( native_held.value_or( 0 ) | command.buttons.value | ctx.buttons ) &
					( cstypes::command_buttons::in_attack | cstypes::command_buttons::in_second_attack );
				if ( !using_object && !ctx.throwing && ( ctx.grenade || !attacks ) &&
					 !features::combat::legit_enabled( ) && settings::g_combat.m_antiaim.enabled.value )
				{
					const auto local=latest_local_player(); const auto player_layout=current_player_bindings();
					if (local && player_layout) {
						ensure_shared_combat_updated(local->identity(), command.number);
						if (const auto aa=antiaim_direction(physical->angles,*local,pawn,entities,*player_layout)) {
							ctx.command_angles=aa->angles; ctx.fixed_antiaim=true;
							fixed_aa = true;
							aa_yaw = aa->angles.y;
						}
					}
				}
				if ( owner != pawn.object || owner_handle != pawn.handle )
				{
					next_strafer = { };
				}
				plan = next_strafer.on_create_move( ctx );
			}
			command_checkpoint checkpoint(command);
			if (!checkpoint.ready()) return;
			const auto functions = native_functions( client );
			if ( plan && !features::movement::apply_strafe_plan( command, native_layout( client ), functions, *plan ) )
			{
				return;
			}

			if ( !plan ) {
				if (!cached) { saved={pawn.object,pawn.handle,command.number,mode,fixed_aa,aa_yaw,plan}; strafer=next_strafer; owner=pawn.object; owner_handle=pawn.handle; pending={}; }
				return;
			}
			auto outgoing = frame;
			outgoing.angles = plan->angles;
			outgoing.protobuf_buttons = command.buttons.value;
			outgoing.protobuf_changed = command.buttons.changed;
			outgoing.protobuf_scroll = command.buttons.scroll;
			auto& base = *proto::impl_ptr<proto::base_usercmd_pb>( command.message.m_base );
			if ( !assign_command_crc( base, outgoing, functions ) )
			{
				return;
			}
			if ( !cached )
			{
				saved = { pawn.object, pawn.handle, command.number, mode, fixed_aa, aa_yaw, plan };
				strafer = next_strafer;
				owner = pawn.object;
				owner_handle = pawn.handle;
				if ( plan && plan->handled && plan->has_end_velocity && !contacted )
				{
					pending = { pawn.object, pawn.handle, command.number, chained ? pending.chain_depth + 1 : 1,
								chained ? pending.raw_flags : raw_pre.flags,
								chained ? pending.raw_vel : raw_pre.networked_velocity,
								chained ? pending.raw_imp : raw_pre.last_movement_impulses,
								chained ? pending.raw_stamina : raw_pre.stamina,
								plan->end_velocity, plan->end_impulse, command.buttons.value };
				}
				else
				{
					pending = { };
				}
			}
			checkpoint.commit();
			reinterpret_cast<std::size_t ( * )( std::uintptr_t )>( command_binding.command_size )(
				reinterpret_cast<std::uintptr_t>( &command ) + proto::message_impl_offset );
			last_air_strafe_seq = command.number;
			if ( fixed_aa )
			{
				strafe_aa_state = { command.number, aa_yaw, plan->angles.y, true };
			}
			if ( plan->angles != frame.angles ||
				 std::any_of( plan->steps.begin( ), plan->steps.begin( ) + plan->size, []( const auto& step ) {
					 return ( step.m_has_bits.bits[ 0 ] & 0x40 ) && step.m_yaw_delta != 0;
				 } ) )
			{
				preserve_input_angles = true;
			}
		}

		bool apply_edges( std::uintptr_t client, const entity_record& pawn, native_command& command, const command_frame& frame, bool jump, bool stop )
		{

			if ( command.number < 0 ||
				 memory::safe_read<int>( pawn.object + runtime_health ).value_or( 0 ) <= 0 ||
				 memory::safe_read<std::uint8_t>( pawn.object + runtime_life ) != 0 ||
				 memory::safe_read<std::uint8_t>( pawn.object + move_type ) != 2 )
			{
				return false;
			}

			const auto hulls = systems::prediction::movement_hulls( );
			if ( !hulls ) return false;
			const auto movement = memory::safe_read<std::uintptr_t>( pawn.object + movement_services ).value_or( 0 );
			if ( !movement ||
				 memory::safe_read<std::uintptr_t>( movement ) != command_binding.movement_vtable )
			{
				return false;
			}
			struct cached_edge_state {
				std::uintptr_t pawn{ };
				std::uint32_t handle{ };
				int sequence{ -1 };
				features::movement::contact_path path{ };
				float surface_friction{ };
				math::vector2 input{ };
			};
			static thread_local auto states_ptr = std::make_unique<std::array<cached_edge_state, max_command_ring_size>>( );
			auto& states = *states_ptr;
			auto& state = states[ std::size_t( command.number ) % states.size( ) ];
			if ( state.sequence != command.number || state.pawn != pawn.object || state.handle != pawn.handle )
			{

				const auto pre = systems::prediction::capture_prestate( pawn.object, movement );

				const auto crouched = memory::safe_read<std::uint8_t>( movement + ducked );
				const auto hull = crouched && *crouched ? hulls->ducked : hulls->standing;
				const auto mins = crouched && *crouched <= 1 ? std::optional{ hull.mins } : std::nullopt;
				const auto maxs = crouched && *crouched <= 1 ? std::optional{ hull.maxs } : std::nullopt;
				const auto generation = bhop_generation.load( std::memory_order_acquire );
				const auto normal = bhop_standable_normal.load( std::memory_order_relaxed );

				if ( !pre || !( pre->flags & 1 ) || !mins || !maxs || ( generation & 1 ) ||
					 !bhop_ready.load( std::memory_order_relaxed ) ||
					 generation != bhop_generation.load( std::memory_order_acquire ) )
				{
					return false;
				}
				state = { pawn.object,			 pawn.handle,
						  command.number,		 { pre->origin, pre->networked_velocity, *mins, *maxs, 0, normal },
						  pre->surface_friction, { frame.forward, frame.left } };
			}

			const auto functions = native_functions( client );
			bool applied = false;
			if ( jump )
			{
				applied = features::movement::edgejump::on_create_move( command, native_layout( client ), functions,
																		state.path, trace_player_bbox, pawn.object );
			}
			if ( !applied && stop )
			{
				const auto generation = physics_generation.load( std::memory_order_acquire );
				if ( ( generation & 1 ) || !physics_ready.load( std::memory_order_relaxed ) )
				{
					return false;
				}
				const features::movement::stop_physics physics{
					friction.load( std::memory_order_relaxed ), stop_speed.load( std::memory_order_relaxed ),
					acceleration.load( std::memory_order_relaxed ), state.surface_friction,
					memory::safe_read<float>(movement + move_maxspeed).value_or(0.f)
				};
				if ( generation != physics_generation.load( std::memory_order_acquire ) )
				{
					return false;
				}
				applied = features::movement::edgestop::on_create_move(
					command, native_layout( client ), functions, state.path, physics, state.input, frame.angles.y,
					trace_player_bbox, pawn.object );
			}
			if ( !applied )
			{
				return false;
			}
			auto outgoing = frame;
			outgoing.protobuf_buttons = command.buttons.value;
			outgoing.protobuf_changed = command.buttons.changed;
			outgoing.protobuf_scroll = command.buttons.scroll;
			auto& base = *proto::impl_ptr<proto::base_usercmd_pb>( command.message.m_base );

			if ( !assign_command_crc( base, outgoing, functions ) )
			{
				return false;
			}
			reinterpret_cast<std::size_t ( * )( std::uintptr_t )>( command_binding.command_size )(
				reinterpret_cast<std::uintptr_t>( &command ) + proto::message_impl_offset );

			return true;
		}
		bool apply_slowwalk( std::uintptr_t client, const entity_view& entities, const entity_record& owner,
							 const entity_record& pawn, const command_frame& frame, float speed )
		{
			if ( speed >= 100.f )
			{
				return false;
			}
			if ( memory::safe_read<int>( pawn.object + runtime_health ).value_or( 0 ) <= 0 ||
				 memory::safe_read<std::uint8_t>( pawn.object + runtime_life ).value_or( 1 ) !=
					 0 ||
				 !( memory::safe_read<std::uint32_t>( pawn.object + flags ).value_or( 0 ) & 1 ) ||
				 memory::safe_read<std::uint8_t>( pawn.object + move_type ) != 2 )
			{
				return false;
			}
			const auto movement = memory::safe_read<std::uintptr_t>( pawn.object + movement_services ).value_or( 0 );
			if ( !movement ||
				 memory::safe_read<std::uintptr_t>( movement ) != command_binding.movement_vtable )
			{
				return false;
			}
			const auto previous = memory::safe_read<math::vector3>( movement + last_impulses );
			if ( !previous || !std::isfinite( previous->x ) || !std::isfinite( previous->y ) )
			{
				return false;
			}
			const auto manager =
				memory::safe_read<std::uintptr_t>( command_binding.manager_storage )
					.value_or( 0 );
			if ( !manager )
			{
				return false;
			}
			const auto controller_index = entities.handle_index( owner.handle );
			if ( controller_index == 0 || controller_index > 64 ) return false;
			const auto ring =
				memory::safe_read<std::uintptr_t>( manager + ( controller_index - 1 ) * 8 ).value_or( 0 );
			if ( !ring )
			{
				return false;
			}
			const auto address = ring + std::size_t( frame.sequence % command_binding.layout.ring.count ) * command_binding.layout.ring.stride;
			if ( memory::safe_read<int>( ring + command_binding.layout.ring.sequence ) != frame.sequence ||
				 memory::safe_read<int>( address + command_binding.layout.ring.number ) != frame.sequence )
			{
				return false;
			}
			auto& cmd = *reinterpret_cast<native_command*>( address );
			const auto raw = reinterpret_cast<std::uintptr_t>( cmd.message.m_base );
			if ( !raw || memory::safe_read<std::uintptr_t>( raw ) != command_binding.layout.base_vtable )
			{
				return false;
			}
			auto& base = *reinterpret_cast<proto::base_usercmd_pb*>( raw + proto::message_impl_offset );
			const auto layout = native_layout( client );
			const auto functions = native_functions( client );
			auto* buttons = command_button_message( base, layout, functions );
			if ( !buttons )
			{
				return false;
			}
			bool grenade = false;
			const auto services = memory::safe_read<std::uintptr_t>( pawn.object + weapon_services ).value_or( 0 );
			if ( services )
			{
				if ( const auto weapon = entities.by_handle(
						 memory::safe_read<std::uint32_t>( services + active_weapon ).value_or( 0xffffffff ) ) )
				{
					const auto data = memory::safe_read<std::uintptr_t>( weapon->object + weapon_data ).value_or( 0 );
					grenade = data && memory::safe_read<std::uint32_t>( data + weapon_type ) == 9;
				}
			}
			const auto generation = physics_generation.load( std::memory_order_acquire );
			if ( ( generation & 1 ) || !physics_ready.load( std::memory_order_relaxed ) )
			{
				return false;
			}
			const bool quantized = quantized_movement.load( std::memory_order_relaxed );
			const auto accelerate = acceleration.load( std::memory_order_relaxed ),
					   drag = friction.load( std::memory_order_relaxed ),
					   stop = stop_speed.load( std::memory_order_relaxed );
			if ( generation != physics_generation.load( std::memory_order_acquire ) )
			{
				return false;
			}
			math::vector2 wanted{ frame.desired_forward, frame.desired_left };
			float duration = 1.f;
			if ( quantized )
			{
				wanted = { std::round( wanted.x ), std::round( wanted.y ) };
				const auto length = std::hypot( wanted.x, wanted.y );
				const float max_speed = memory::safe_read<float>(movement + move_maxspeed).value_or(0.f);
				const auto velocity =
					memory::safe_read<math::vector3>( pawn.object + runtime_velocity );
				if ( !std::isfinite( max_speed ) || max_speed <= 0 || max_speed > 2000 || !velocity ||
					 !std::isfinite( velocity->x ) || !std::isfinite( velocity->y ) )
				{
					return false;
				}
				if ( length > 0.f )
				{
					const auto yaw = frame.angles.y * std::numbers::pi_v<float> / 180.f;
					const auto x = ( std::cos( yaw ) * wanted.x - std::sin( yaw ) * wanted.y ) / length;
					const auto y = ( std::sin( yaw ) * wanted.x + std::cos( yaw ) * wanted.y ) / length;
					const auto projected = velocity->x * x + velocity->y * y;
					const auto target_speed = max_speed * speed / 100.f;
					const auto resistance = drag * std::max( std::hypot( velocity->x, velocity->y ), stop );
					static thread_local movement_speed_controller controller;
					const auto now =
						std::chrono::duration<double>( std::chrono::steady_clock::now( ).time_since_epoch( ) ).count( );
					duration = controller.update( ( std::uint64_t( owner.handle ) << 32 ) | pawn.handle, frame.sequence,
												  now, target_speed, projected, resistance, accelerate * max_speed );
				}
				else
				{
					duration = 0.f;
				}
			}
			else
			{
				wanted = slowwalk_axes( wanted.x, wanted.y, speed );
			}

			auto& moves = base.m_subtick_moves;
			const auto previous_size = moves.m_current_size;
			const bool reserved_first = acquire_command_step( moves, layout, functions ) != nullptr;
			const bool reserved_second = reserved_first && acquire_command_step( moves, layout, functions ) != nullptr;
			moves.m_current_size = previous_size;
			if ( !reserved_second )
			{
				return false;
			}
			desubtick_command( base, grenade );
			auto* first = acquire_command_step( base.m_subtick_moves, layout, functions );
			if ( !first )
			{
				return false;
			}
			const math::vector2 initial = duration > 0.f ? wanted : math::vector2{ };
			first->set_button( 0 );
			first->set_pressed( false );
			first->set_when( 0.f );
			first->set_analog_forward_delta( initial.x - previous->x );
			first->set_analog_left_delta( initial.y - previous->y );
			if ( quantized && duration > 0.f && duration < 1.f )
			{
				auto* release = acquire_command_step( base.m_subtick_moves, layout, functions );
				if ( !release )
				{
					return false;
				}
				release->set_button( 0 );
				release->set_pressed( false );
				release->set_when( duration );
				release->set_analog_forward_delta( -wanted.x );
				release->set_analog_left_delta( -wanted.y );
			}
			base.set_forwardmove( previous->x );
			base.set_leftmove( previous->y );
			const auto before = cmd.buttons.value;
			cmd.buttons.value = command_direction_buttons( before, base.m_forwardmove, base.m_leftmove );
			cmd.buttons.changed |= ( before ^ cmd.buttons.value ) & 0x618;
			cmd.buttons.scroll &= ~std::uint64_t( 0x618 );
			sort_command_steps( base.m_subtick_moves );
			buttons->set_buttonstate1( cmd.buttons.value );
			buttons->set_buttonstate2( cmd.buttons.changed );
			buttons->set_buttonstate3( cmd.buttons.scroll );
			base.m_has_bits.bits[ 0 ] |= 2;
			auto outgoing = frame;
			outgoing.protobuf_buttons = cmd.buttons.value;
			outgoing.protobuf_changed = cmd.buttons.changed;
			outgoing.protobuf_scroll = cmd.buttons.scroll;
			if ( !assign_command_crc( base, outgoing, functions ) )
			{
				return false;
			}
			reinterpret_cast<std::size_t ( * )( std::uintptr_t )>( command_binding.command_size )(
				address + 0x10 );
			return true;
		}
		void apply_fastladder( std::uintptr_t movement, std::uintptr_t command );

		std::optional<math::vector3> replay_shoot_position( const proto::input_history_entry& entry )
		{
			const auto address = reinterpret_cast<std::uintptr_t>(entry.m_shoot_position);
			if ( !entry.has_shoot_position() || !address ||
				memory::safe_read<std::uintptr_t>(address) != command_binding.protobuf.vector_vtable ) return {};
			const auto position = memory::safe_read<proto::msg_vector>(address + proto::message_impl_offset);
			if ( !position || !std::isfinite(position->x()) || !std::isfinite(position->y()) || !std::isfinite(position->z()) ) return {};
			return math::vector3{position->x(), position->y(), position->z()};
		}

		struct replay_shot {
			int sequence{ -1 };
			std::uint64_t owner{}, attack{};
			std::uintptr_t weapon{};
			bool hidden{};
			std::array<proto::subtick_move_step,64> attack_steps{};
			int attack_step_count{};
			bool backtrack{}, preserve_player_clock{};
			math::vector3 angles{}, base_angles{}, camera{};
			int render_tick{};
			float render_frac{};
			bool has_render_tick{}, has_render_frac{};
			replay_player_clock player_clock{};
			std::optional<math::vector3> shoot_position;
			std::optional<int> target_index;
			std::optional<proto::msg_vector> target_origin, target_head;
			std::optional<proto::msg_qangle> target_angles;
			std::optional<proto::interpolation_info_cl> cl_interp;
			std::optional<proto::interpolation_info> sv_interp0, sv_interp1;
		};

		std::optional<replay_shot> capture_replay_shot( native_command& command, std::uint64_t owner, std::uint64_t requested, const math::vector3& camera )
		{
			constexpr auto attacks = cstypes::command_buttons::in_attack | cstypes::command_buttons::in_second_attack;
			const auto attack = command.buttons.value & attacks & requested;
			const auto count = command.message.input_history_size( );
			if ( !attack || count <= 0 || !repeated_valid( command.message.m_input_history ) ) return {};
			const auto* entry = command.message.mutable_input_history( count - 1 );
			const auto* angles = entry ? entry->view_angles( ) : nullptr;
			if ( !angles || !std::isfinite( angles->x( ) ) || !std::isfinite( angles->y( ) ) || !std::isfinite( angles->z( ) ) ) return {};
			replay_shot result;
			result.sequence = command.number; result.owner = owner; result.attack = attack;
			result.weapon=features::combat::g_shared.ctx().weapon; result.camera=camera;
			result.backtrack = settings::g_combat.m_ragebot.backtrack.value;
			const auto weapon_type = features::combat::g_shared.ctx( ).weapon_type;
			const bool firearm = weapon_type >= cstypes::weapon_type::pistol && weapon_type <= cstypes::weapon_type::lmg;
			result.preserve_player_clock = firearm || result.backtrack || settings::g_combat.m_ragebot.get_group( weapon_type ).effective_spread_mode( ) != 0;
			result.angles = { angles->x( ), angles->y( ), angles->z( ) };
			const auto* base = proto::impl_ptr<proto::base_usercmd_pb>( command.message.m_base );
			const auto* base_view = base ? base->viewangles( ) : nullptr;
			if ( !base_view ) return {};
			result.base_angles = { base_view->x( ), base_view->y( ), base_view->z( ) };
			result.hidden=features::combat::distinct_shot_pose(result.base_angles,result.angles);
			if ( !repeated_valid(base->m_subtick_moves) || base->subtick_moves_size()>64 ) return {};
			for ( int i=0; i<base->subtick_moves_size(); ++i ) {
				const auto raw=reinterpret_cast<std::uintptr_t>(base->m_subtick_moves.m_rep->elements[i]);
				if ( memory::safe_read<std::uintptr_t>(raw)!=command_binding.layout.subtick_vtable ) return {};
				const auto source=memory::safe_read<proto::subtick_move_step>(raw+proto::message_impl_offset);
				if ( !source || !std::isfinite(source->when()) || source->when()<0.f || source->when()>1.f ) return {};
				if ( !(source->m_has_bits.bits[0] & 1u) || !(source->button() & attack) ) continue;
				auto& edge=result.attack_steps[result.attack_step_count++];
				edge.set_button(source->button() & attack); edge.set_pressed(source->pressed()); edge.set_when(source->when());
			}
			if ( result.preserve_player_clock )
			{
				result.player_clock = capture_replay_player_clock( *entry );
				result.shoot_position = replay_shoot_position(*entry);
				if ( entry->has_shoot_position() && !result.shoot_position ) return {};
			}
			if ( result.backtrack )
			{
				result.render_tick = entry->m_render_tick_count; result.render_frac = entry->m_render_tick_fraction;
				result.has_render_tick = entry->has_render_tick_count( ); result.has_render_frac = entry->has_render_tick_fraction( );
				if ( entry->has_target_ent_index() ) result.target_index = entry->target_ent_index();
				if ( const auto* value = entry->has_target_abs_pos_check() ? entry->target_abs_pos_check() : nullptr ) result.target_origin = *value;
				if ( const auto* value = entry->has_target_head_pos_check() ? entry->target_head_pos_check() : nullptr ) result.target_head = *value;
				if ( const auto* value = entry->has_target_abs_ang_check() ? entry->target_abs_ang_check() : nullptr ) result.target_angles = *value;
				if ( entry->has_cl_interp( ) && entry->cl_interp( ) ) result.cl_interp = *entry->cl_interp( );
				if ( entry->has_sv_interp0( ) && entry->sv_interp0( ) ) result.sv_interp0 = *entry->sv_interp0( );
				if ( entry->has_sv_interp1( ) && entry->sv_interp1( ) ) result.sv_interp1 = *entry->sv_interp1( );
			}
			return result;
		}
		bool apply_replay_shot( native_command& command, const command_frame& frame, const replay_shot& shot, std::uintptr_t input, bool private_shot )
		{
			command_checkpoint checkpoint(command);
			if ( !checkpoint.ready() || shot.weapon!=features::combat::g_shared.ctx().weapon ||
				shot.attack_step_count<0 || shot.attack_step_count>int(shot.attack_steps.size()) ||
				shot.backtrack != settings::g_combat.m_ragebot.backtrack.value || !prepare_command_history(command) ) return false;
			auto* base = proto::impl_ptr<proto::base_usercmd_pb>( command.message.m_base );
			const auto count = command.message.input_history_size( );
			auto* entry = count > 0 ? command.message.mutable_input_history( count - 1 ) : nullptr;
			auto* view = base ? base->mutable_viewangles( ) : nullptr;
			auto* history_view = entry ? entry->mutable_view_angles( ) : nullptr;
			auto* buttons = base ? command_button_message( *base, command_binding.layout, command_binding.protobuf.functions ) : nullptr;
			if ( !base || !entry || !view || !history_view || !buttons ) return false;
			if ( shot.preserve_player_clock )
			{
				const auto eye = replay_shoot_position(*entry);
				// The captured angles were checked from this history origin.
				if ( entry->has_shoot_position() != eye.has_value() || eye != shot.shoot_position ) return false;
			}
			if ( shot.attack_step_count && !replace_command_steps(*base,command_binding.layout,
				command_binding.protobuf.functions,shot.attack,0,
				std::span(shot.attack_steps.data(),std::size_t(shot.attack_step_count))) ) return false;
			math::vector3 old_forward{}, old_right{}, new_forward{}, new_right{};
			math::helpers::angle_vectors_2d( view->y( ), old_forward, old_right );
			math::helpers::angle_vectors_2d( shot.base_angles.y, new_forward, new_right );
			const auto movement = old_forward * base->forwardmove( ) + old_right * base->leftmove( );
			const auto pitch_sign = std::cos( shot.base_angles.x * ( std::numbers::pi_v<float> / 180.f ) ) < 0.f ? -1.f : 1.f;
			base->set_forwardmove( std::clamp( new_forward.dot( movement ) * pitch_sign, -1.f, 1.f ) );
			base->set_leftmove( std::clamp( new_right.dot( movement ), -1.f, 1.f ) );
			view->set_x( shot.base_angles.x ); view->set_y( shot.base_angles.y ); view->set_z( shot.base_angles.z );
			history_view->set_x( shot.angles.x ); history_view->set_y( shot.angles.y ); history_view->set_z( shot.angles.z );
			if ( shot.preserve_player_clock )
			{
				restore_replay_player_clock( *entry, shot.player_clock );
			}
			if ( shot.backtrack )
			{
				if ( shot.target_index ) entry->set_target_ent_index(*shot.target_index);
				if ( shot.target_origin && entry->mutable_target_abs_pos_check() ) *entry->mutable_target_abs_pos_check() = *shot.target_origin;
				if ( shot.target_head && entry->mutable_target_head_pos_check() ) *entry->mutable_target_head_pos_check() = *shot.target_head;
				if ( shot.target_angles && entry->mutable_target_abs_ang_check() ) *entry->mutable_target_abs_ang_check() = *shot.target_angles;
				if ( shot.has_render_tick ) entry->set_render_tick_count( shot.render_tick );
				if ( shot.has_render_frac ) entry->set_render_tick_fraction( shot.render_frac );
				if ( shot.cl_interp && entry->mutable_cl_interp( ) ) *entry->mutable_cl_interp( ) = *shot.cl_interp;
				if ( shot.sv_interp0 && entry->mutable_sv_interp0( ) ) *entry->mutable_sv_interp0( ) = *shot.sv_interp0;
				if ( shot.sv_interp1 && entry->mutable_sv_interp1( ) ) *entry->mutable_sv_interp1( ) = *shot.sv_interp1;
			}
			command.buttons.value |= shot.attack; command.buttons.changed |= shot.attack;
			if ( shot.attack & cstypes::command_buttons::in_attack ) command.message.set_attack1_start_history_index( count - 1 );
			if ( shot.attack & cstypes::command_buttons::in_second_attack ) command.message.set_attack2_start_history_index( count - 1 );
			buttons->set_buttonstate1( command.buttons.value ); buttons->set_buttonstate2( command.buttons.changed ); buttons->set_buttonstate3( command.buttons.scroll );
			base->m_has_bits.bits[ 0 ] |= 2;
			auto outgoing = frame;
			outgoing.forward = base->forwardmove( ); outgoing.left = base->leftmove( );
			outgoing.protobuf_buttons = command.buttons.value; outgoing.protobuf_changed = command.buttons.changed;
			outgoing.protobuf_scroll = command.buttons.scroll; outgoing.angles = shot.base_angles;
			const bool crc = assign_command_crc( *base, outgoing, command_binding.protobuf.functions );
			if ( command_binding.command_size ) reinterpret_cast<std::size_t ( * )( std::uintptr_t )>( command_binding.command_size )( reinterpret_cast<std::uintptr_t>( &command ) + proto::message_impl_offset );

			if ( !crc ) return false;
			if ( shot.preserve_player_clock && (private_shot || shot.angles.z != 0.f) )
			{
				const auto active = memory::safe_read<int>(input + command_binding.input.layout.count);
				if ( active && *active > 0 && *active <= 4096 )
				{
					const auto before = read_input_angles_object(input, command_binding.input.layout);
					if ( !before ) return false;
					if ( !write_shot_input_angles(command_binding.input, input, shot.angles) )
					{
						reinterpret_cast<void (*)(std::uintptr_t,int,const math::vector3*)>(command_binding.input.setter)(input,0,&*before);
						return false;
					}
				}
			}
			checkpoint.commit();
			return true;
		}
		struct replay_synthetic_buttons {
			int sequence{};
			std::uint64_t mask{}, value{}, changed{}, scroll{}, edges{};
			bool legit_trigger{};
		};
		bool apply_replay_synthetic( native_command& command, const command_frame& frame, const replay_synthetic_buttons& saved )
		{
			auto* base = proto::impl_ptr<proto::base_usercmd_pb>( command.message.m_base );
			auto* buttons = base ? command_button_message( *base, command_binding.layout, command_binding.protobuf.functions ) : nullptr;
			if ( !base || !buttons || !base->viewangles( ) || !repeated_valid( base->m_subtick_moves ) ) return false;
			const auto mask = saved.mask & ~frame.buttons;
			command.buttons.value = ( command.buttons.value & ~mask ) | ( saved.value & mask );
			command.buttons.changed = ( command.buttons.changed & ~mask ) | ( saved.changed & mask );
			command.buttons.scroll = ( command.buttons.scroll & ~mask ) | ( saved.scroll & mask );
			for ( const auto button : { cstypes::command_buttons::in_attack, cstypes::command_buttons::in_second_attack } )
			{
				if ( !( saved.edges & mask & button ) ) continue;
				const bool pressed = ( saved.value & button ) != 0;
				bool present = false;
				for ( int i = 0; i < base->subtick_moves_size( ); ++i ) {
					const auto* step = base->mutable_subtick_moves( i );
					if ( step && ( step->button( ) & button ) && step->pressed( ) == pressed ) { present = true; break; }
				}
				if ( !present ) {
					const auto* last = base->subtick_moves_size( ) ? base->mutable_subtick_moves( base->subtick_moves_size( ) - 1 ) : nullptr;
					const auto when = last ? std::clamp( last->when( ), 0.f, 1.f ) : 0.f;
					auto* step = acquire_command_step( base->m_subtick_moves, command_binding.layout, command_binding.protobuf.functions );
					if ( !step ) return false;
					step->set_button( button ); step->set_pressed( pressed ); step->set_when( when );
				}
			}
			buttons->set_buttonstate1( command.buttons.value ); buttons->set_buttonstate2( command.buttons.changed ); buttons->set_buttonstate3( command.buttons.scroll );
			base->m_has_bits.bits[ 0 ] |= 2;
			auto outgoing = frame; const auto* v = base->viewangles( );
			outgoing.angles = { v->x( ), v->y( ), v->z( ) };
			outgoing.forward = base->forwardmove( ); outgoing.left = base->leftmove( );
			outgoing.protobuf_buttons = command.buttons.value; outgoing.protobuf_changed = command.buttons.changed; outgoing.protobuf_scroll = command.buttons.scroll;
			if ( !assign_command_crc( *base, outgoing, command_binding.protobuf.functions ) ) return false;
			if ( saved.legit_trigger && frame.history > 0 )
			{
				if ( mask & cstypes::command_buttons::in_second_attack ) command.message.set_attack2_start_history_index( frame.history - 1 );
				else if ( mask & cstypes::command_buttons::in_attack ) command.message.set_attack1_start_history_index( frame.history - 1 );
			}
			return true;
		}
		struct antiaim_schema_fields {
			std::optional<std::uint32_t> move_type, buttons, impulses, forward, left, pin, throw_time, movement, duck_amount;
		};
		const antiaim_schema_fields& antiaim_schema()
		{
			static std::uintptr_t module_base{}; static std::string build; static antiaim_schema_fields fields{};
			if (!command_module) return fields;
			if (module_base != command_module->base || build != command_module->build_id) {
				auto find=[](const char* cls,const char* field) { return systems::schemas::try_lookup(cls,fnv1a::runtime_hash(field)); };
				fields={find("C_BaseEntity","m_nActualMoveType"),find("CPlayer_MovementServices","m_nButtons"),
					find("CPlayer_MovementServices","m_vecLastMovementImpulses"),find("CPlayer_MovementServices","m_flCmdForwardMove"),
					find("CPlayer_MovementServices","m_flCmdLeftMove"),find("C_BaseCSGrenade","m_bPinPulled"),find("C_BaseCSGrenade","m_fThrowTime"),
					find("C_BasePlayerPawn","m_pMovementServices"),find("CCSPlayer_MovementServices","m_flDuckAmount")};
				module_base=command_module->base; build=command_module->build_id;

			}
			return fields;
		}
		std::optional<features::combat::antiaim_logic::result> antiaim_direction( const math::vector3& camera, const local_player& local, const entity_record& pawn, const entity_view& entities, const player_esp_layout& layout )
		{
			using namespace features::combat::antiaim_logic;
			const auto& config=settings::g_combat.m_antiaim;
			const auto& weapon=features::combat::g_shared.ctx();
			const auto& aa_fields = antiaim_schema();
			const auto move_offset = aa_fields.move_type;
			const auto move=move_offset ? memory::safe_read<std::uint8_t>(pawn.object+*move_offset) : std::nullopt;
			if (!move || *move != cstypes::move_type::walk ||
				(weapon.valid && weapon.weapon_type == cstypes::weapon_type::c4) ||
				!safe_for_pose(config.enabled.value,local.alive(),local.in_freezetime,local.in_cinematic,false,false)) return {};
			const auto eye=read_eye_position(pawn);
			if (!eye || !std::isfinite(camera.x) || !std::isfinite(camera.y)) return {};
			float duck = 0.f;
			if ( aa_fields.movement && aa_fields.duck_amount ) {
				const auto services = memory::safe_read<std::uintptr_t>( pawn.object + *aa_fields.movement ).value_or( 0 );
				const auto raw = services ? memory::safe_read<float>( services + *aa_fields.duck_amount ) : std::nullopt;
				if ( raw && std::isfinite( *raw ) ) duck = std::clamp( *raw, 0.f, 1.f );
			}

			std::array<opponent,64> opponents{}; std::size_t count=0;
			using yaw_mode = settings::combat::antiaim::yaw_mode;
			const bool freestanding = config.yaw == yaw_mode::freestanding;
			const int manual_side = config.manual_left.value ? -1 : config.manual_right.value ? 1 : 0;
			const bool manual_override = manual_side != 0 || config.manual_back.value;
			const bool targets = freestanding || config.yaw == yaw_mode::at_target || config.avoid_backstab.value;
			struct freestanding_candidate {
				entity_record pawn{};
				math::vector3 eye{};
				float score{}, dist_sqr{};
				float damage{ 110.f }, penetration{ 2.f }, range_modifier{ .98f }, range{ 8192.f };
				bool visible{};
			};
			std::array<freestanding_candidate, 64> candidates{};
			std::size_t candidate_count = 0;

			if (targets) for (int i=1;i<=64;++i) {
				const auto controller=entities.by_index(i);
				if (!controller || controller->handle==local.controller_handle || memory::safe_read<std::uintptr_t>(controller->object)!=layout.controller_vtable) continue;
				const auto handle=memory::safe_read<std::uint32_t>(controller->object+layout.pawn_handle);
				const auto enemy=handle ? entities.by_handle(*handle) : std::nullopt;
				if (!enemy || memory::safe_read<std::uintptr_t>(enemy->object)!=layout.pawn_vtable) continue;
				const auto health=memory::safe_read<int>(enemy->object+layout.health);
				const auto team=memory::safe_read<std::uint8_t>(enemy->object+layout.team);
				if (!health || *health<=0 || !team || !local.other_team(*team) || memory::safe_read<std::uint8_t>(enemy->object+layout.life)!=0) continue;
				const auto enemy_eye=read_eye_position(*enemy);
				if (!enemy_eye) continue;

				opponent candidate{}; candidate.valid=true; candidate.eye=*enemy_eye;
				const auto enemy_angle=memory::safe_read<math::vector3>(enemy->object+combat_offset({"C_CSPlayerPawn","m_angEyeAngles"}));
				if (enemy_angle && std::isfinite(enemy_angle->x) && std::isfinite(enemy_angle->y)) math::helpers::angle_vectors_left(*enemy_angle,&candidate.forward);
				if (freestanding || config.yaw == settings::combat::antiaim::yaw_mode::at_target) {
					const auto trace=trace_line(*eye,*enemy_eye,pawn.object);
					candidate.visible=trace && !trace->all_solid && (!trace->hit || trace->hit_entity==enemy->object);
				}

				float w_damage = 110.f, w_pen = 2.f, w_range_mod = .98f, w_range = 8192.f;
				const bool need_weapon = ( freestanding && !manual_override ) || ( config.avoid_backstab.value && ( *enemy_eye - *eye ).length_2d( ) < 350.f );
				if ( need_weapon ) {
					const auto services=memory::safe_read<std::uintptr_t>(enemy->object+layout.weapon_services).value_or(0);
					const auto active=services ? memory::safe_read<std::uint32_t>(services+layout.active_weapon) : std::nullopt;
					const auto held=active ? entities.by_handle(*active) : std::nullopt;
					const auto vdata=held ? memory::safe_read<std::uintptr_t>(held->object+layout.vdata).value_or(0) : 0;
					const auto kind=vdata ? memory::safe_read<std::uint32_t>(vdata+combat_offset({"CCSWeaponBaseVData","m_WeaponType"})) : std::nullopt;
					if ( config.avoid_backstab.value && ( *enemy_eye - *eye ).length_2d( ) < 350.f )
						candidate.knife=kind && *kind==cstypes::weapon_type::knife;
					if ( freestanding && !manual_override && vdata && kind &&
						 *kind != cstypes::weapon_type::knife && *kind != cstypes::weapon_type::c4 && *kind != cstypes::weapon_type::grenade )
					{
						const auto dmg = memory::safe_read<int>( vdata + combat_offset( { "CCSWeaponBaseVData", "m_nDamage" } ) ).value_or( 0 );
						const auto pen = memory::safe_read<float>( vdata + combat_offset( { "CCSWeaponBaseVData", "m_flPenetration" } ) ).value_or( 0.f );
						const auto rmod = memory::safe_read<float>( vdata + combat_offset( { "CCSWeaponBaseVData", "m_flRangeModifier" } ) ).value_or( 0.f );
						const auto rng = memory::safe_read<float>( vdata + combat_offset( { "CCSWeaponBaseVData", "m_flRange" } ) ).value_or( 0.f );
						if ( dmg > 0 && std::isfinite( pen ) && pen > 0.f && std::isfinite( rmod ) && rmod > 0.f && rmod <= 1.f && std::isfinite( rng ) && rng > 100.f ) {
							w_damage = static_cast<float>( dmg );
							w_pen = pen;
							w_range_mod = rmod;
							w_range = rng;
						}
					}
				}
				if ( freestanding && !manual_override )
				{
					const auto delta = *enemy_eye - *eye;
					const float dist_sqr = delta.length_sqr( );
					const float dist = std::sqrt( dist_sqr );
					if ( std::isfinite( dist ) && dist > .001f )
					{
						const auto angle = math::helpers::calculate_angle( *eye, *enemy_eye );
						const float fov = math::helpers::angle_distance( camera, angle );
						const auto toward_us = ( -delta ) / dist;
						const float score = fov * 4.f + dist * .01f - std::clamp( candidate.forward.dot( toward_us ), -1.f, 1.f ) * 25.f - ( candidate.visible ? 15.f : 0.f );
						if ( std::isfinite( score ) )
							candidates[ candidate_count++ ] = { *enemy, *enemy_eye, score, dist_sqr, w_damage, w_pen, w_range_mod, w_range, candidate.visible };
					}
				}
				opponents[count++]=candidate;
			}
			options params{};
			params.pitch=static_cast<pitch_mode>(config.pitch.value);
			params.at_target = config.yaw == yaw_mode::at_target || config.yaw == yaw_mode::freestanding;
			params.custom_yaw = config.yaw_degrees.value;
			if ( config.yaw == yaw_mode::spin ) {
				if ( !local.current_time ) return {};
				params.spin_yaw = spin_angle( *local.current_time, config.spin_speed.value );
				if ( !params.spin_yaw ) return {};
			}
			params.avoid_backstab = config.avoid_backstab.value;
			params.compensate_roll = config.auto_yaw_adjust.value;
			params.manual_side = manual_side;
			params.manual_back = config.manual_back.value;
			if ( config.jitter.value != settings::combat::antiaim::jitter_mode::off ) {
				const std::uint64_t tick_step = local.current_time
					? static_cast<std::uint64_t>( std::max<std::int64_t>( 0, std::llround( *local.current_time * 64.0 ) ) )
					: 0ull;
				params.jitter_delta = jitter_offset( static_cast<jitter_mode>( config.jitter.value ),
					config.jitter_range.value, tick_step );
			}

			static thread_local cover_latch cover;
			std::optional<float> proposed_offset;
			float threat_yaw = 0.f;
			std::uint32_t threat_handle = 0;
			float base_dmg = 0.f, proposed_dmg = 0.f, active_dmg = 0.f;
			if ( freestanding && !manual_override && candidate_count > 0 )
			{
				const std::size_t eval_n = std::min<std::size_t>( candidate_count, 3 );
				std::partial_sort( candidates.begin( ), candidates.begin( ) + eval_n, candidates.begin( ) + candidate_count,
					[]( const auto& a, const auto& b ) { return a.score < b.score; } );

				const auto& primary = candidates[ 0 ];
				threat_handle = primary.pawn.handle;
				threat_yaw = math::helpers::calculate_angle( *eye, primary.eye ).y;
				const auto world = entities.by_index( 0 );
				const auto backend = velocity::game::acquire_trace_backend( );

				const auto trace_ray = [&]( velocity::game::trace_line_batch* batch, const math::vector3& a, const math::vector3& b, std::uintptr_t skip ) {
					if ( batch ) return velocity::game::execute_trace_line_batch( *batch, a, b );
					if ( backend ) return velocity::game::execute_trace( *backend, {}, a, b, skip, 0x1c3003, 4 );
					return trace_line( a, b, skip, 0x1c3003, 4 );
				};
				const auto probe_exposure = [&]( const freestanding_candidate& enemy, const math::vector3& target ) -> float {
					const auto delta = target - enemy.eye;
					const float total = delta.length( );
					if ( !std::isfinite( total ) || total <= .001f || total > enemy.range ) return 0.f;
					const auto dir = delta / total;

					velocity::game::trace_line_batch batch;
					const bool has_batch = backend && velocity::game::prepare_trace_line_batch( batch, *backend, enemy.pawn.object, 0x1c3003, 4 );
					auto* batch_ptr = has_batch ? &batch : nullptr;

					auto current = enemy.eye;
					float damage = enemy.damage;
					for ( int remaining = 4; remaining >= 0; --remaining ) {
						const auto trace = trace_ray( batch_ptr, current, target, enemy.pawn.object );
						if ( !trace || trace->all_solid ) return 0.f;
						damage *= std::pow( enemy.range_modifier, ( trace->end - current ).length( ) / 500.f );
						if ( damage < 1.f ) return 0.f;
						if ( !trace->hit || trace->hit_entity == pawn.object ) return damage;
						if ( !remaining || ( trace->end - enemy.eye ).length( ) > 3000.f ) return 0.f;

						if ( trace->hit_entity && ( !world || trace->hit_entity != world->object ) &&
							 memory::safe_read<std::uintptr_t>( trace->hit_entity ) == layout.pawn_vtable )
						{
							current = trace->end + dir * 2.f;
							if ( ( current - enemy.eye ).dot( dir ) >= total ) return damage;
							continue;
						}

						const auto entry = read_ballistic_surface( trace->surface );
						if ( !entry || entry->penetration < .1f ) return 0.f;

						std::optional<velocity::game::trace_result> exit_hit;
						for ( float step = 4.f; step <= 90.f; step += 4.f ) {
							const auto rev = trace_ray( batch_ptr, trace->end + dir * step, trace->end - dir * .03125f, enemy.pawn.object );
							if ( !rev || rev->all_solid || !rev->hit || rev->fraction <= .001f || rev->normal.dot( dir ) <= 0.f ) continue;
							if ( ( rev->end - trace->end ).length_sqr( ) <= .0001f ) continue;
							exit_hit = rev;
							break;
						}
						if ( !exit_hit ) return 0.f;
						const auto leaving = read_ballistic_surface( exit_hit->surface );
						if ( !leaving || leaving->penetration < .1f ) return 0.f;

						const float thickness_sqr = ( exit_hit->end - trace->end ).length_sqr( );
						damage = penetration_remaining( damage, enemy.penetration,
							{ entry->penetration, entry->damage, entry->material },
							{ leaving->penetration, leaving->damage, leaving->material }, thickness_sqr );
						damage *= std::pow( enemy.range_modifier, std::sqrt( thickness_sqr ) / 500.f );
						if ( damage < 1.f ) return 0.f;
						current = exit_hit->end + dir * .03125f;
						if ( ( current - enemy.eye ).dot( dir ) >= total ) return damage;
					}
					return 0.f;
				};

				const auto head_at_yaw = [&]( float yaw ) {
					return *eye + head_probe_offset( params.pitch, applied_yaw( yaw, params.compensate_roll ), duck );
				};
				struct eval_sample {
					float offset{}, worst_dmg{}, edge_dmg{}, sum_dmg{}, danger{};
				};
				const auto evaluate_offset = [&]( float offset, bool check_edges ) -> eval_sample {
					const float yaw = normalize_yaw( threat_yaw + offset );
					const auto head = head_at_yaw( yaw );
					float worst = 0.f, sum = 0.f;
					for ( std::size_t ti = 0; ti < eval_n; ++ti ) {
						const float dmg = probe_exposure( candidates[ ti ], head );
						worst = std::max( worst, dmg );
						sum += dmg;
					}
					float edge = worst;
					if ( check_edges ) {
						auto to_head = head - primary.eye;
						to_head.z = 0.f;
						const float len2d = to_head.length_2d( );
						if ( len2d > .001f ) {
							const math::vector3 side{ -to_head.y / len2d, to_head.x / len2d, 0.f };
							const float d1 = probe_exposure( primary, head + side * 4.f );
							const float d2 = probe_exposure( primary, head - side * 4.f );
							edge = std::max( d1, d2 );
						}
					}
					const float away_penalty = std::abs( normalize_yaw( offset - 180.f ) ) * .005f;
					return { offset, worst, edge, sum, worst + .35f * edge + .05f * sum + away_penalty };
				};

				const auto base = evaluate_offset( 180.f, true );
				base_dmg = base.worst_dmg;

				constexpr std::array<float, 7> alt_offsets{ 90.f, -90.f, 135.f, -135.f, 45.f, -45.f, 0.f };
				eval_sample best = base;
				bool found_better = false;
				for ( const float offset : alt_offsets ) {
					const auto cand_eval = evaluate_offset( offset, false );
					if ( !found_better || cand_eval.danger < best.danger ) {
						best = cand_eval;
						found_better = true;
					}
				}
				if ( found_better && best.worst_dmg < 35.f ) {
					best = evaluate_offset( best.offset, true );
					// Refine among all hidden alternatives with head-edge margin included.
					for ( const float offset : alt_offsets ) {
						if ( std::abs( normalize_yaw( offset - best.offset ) ) < 1.f ) continue;
						const auto rough = evaluate_offset( offset, false );
						if ( rough.worst_dmg <= best.worst_dmg + 12.f ) {
							const auto refined = evaluate_offset( offset, true );
							if ( refined.danger < best.danger ) best = refined;
						}
					}
				}

				const bool reduces_center = base.worst_dmg >= 15.f && best.worst_dmg + 10.f < base.worst_dmg;
				const bool reduces_edge = base.worst_dmg < 15.f && best.worst_dmg <= base.worst_dmg &&
					base.edge_dmg >= 20.f && best.edge_dmg + 10.f < base.edge_dmg;
				if ( found_better && ( reduces_center || reduces_edge ) ) {
					proposed_offset = best.offset;
					proposed_dmg = best.worst_dmg;
				}
				if ( const auto current_active = cover.current_offset( ) ) {
					if ( proposed_offset && std::abs( normalize_yaw( *current_active - *proposed_offset ) ) < 5.f ) {
						active_dmg = proposed_dmg;
					}
					else {
						active_dmg = evaluate_offset( *current_active, false ).worst_dmg;
					}
				}
			}

			if ( !freestanding || manual_override || candidate_count == 0 ) cover = {};
			else
			{
				const auto latched_offset = cover.update( local.identity( ), threat_handle, proposed_offset,
					proposed_dmg, active_dmg, base_dmg, cover_latch::clock::now( ) );
				if ( latched_offset )
				{
					params.cover_yaw = normalize_yaw( threat_yaw + *latched_offset );
				}
			}

			return select( camera, *eye, std::span( opponents ).first( count ), params );
		}
		struct combat_assist_plan {
			std::optional<math::vector3> world_movement;
			std::optional<math::vector3> reference_angles;
			std::optional<math::vector3> previous_impulses;
			std::optional<bool> duck;
			bool on_ground{ true };
		};
		bool apply_combat_assists(native_command& command, const combat_assist_plan& plan)
		{
			auto* base=proto::impl_ptr<proto::base_usercmd_pb>(command.message.m_base);
			if (!base || !base->viewangles()) return false;
			bool changed=false;
			if (plan.world_movement) {
				if (last_air_strafe_seq == command.number) {
					strafe_chain_invalidate.store(true, std::memory_order_release);
					if (strafe_aa_state.sequence == command.number) strafe_aa_state.applied = false;
					if (plan.reference_angles && std::isfinite(plan.reference_angles->x) && std::isfinite(plan.reference_angles->y)) {
						auto* va = base->mutable_viewangles();
						va->set_x(plan.reference_angles->x);
						va->set_y(plan.reference_angles->y);
						va->set_z(plan.reference_angles->z);
						const auto hcount = command.message.input_history_size();
						if (hcount > 0 && hcount <= 64 && repeated_valid(command.message.m_input_history)) {
							for (int i = 0; i < hcount; ++i) {
								auto* entry = command.message.mutable_input_history(i);
								if (entry && entry->m_view_angles && proto::impl_ptr<proto::msg_qangle>(entry->m_view_angles)) {
									auto* hva = entry->mutable_view_angles();
									hva->set_x(plan.reference_angles->x);
									hva->set_y(plan.reference_angles->y);
									hva->set_z(plan.reference_angles->z);
								}
							}
						}
					}
				}
				math::vector3 forward{},left{};
				math::helpers::angle_vectors_2d(base->viewangles()->y(),forward,left);
				math::vector2 wanted{forward.dot(*plan.world_movement),left.dot(*plan.world_movement)};
				const float mag = std::hypot(wanted.x, wanted.y);
				if (mag > 1.f) { wanted.x /= mag; wanted.y /= mag; }
				if (set_command_movement(*base,command_binding.layout,wanted)) {
					auto final_move = wanted;
					const bool use_quant = physics_ready.load(std::memory_order_relaxed) &&
						quantized_movement.load(std::memory_order_relaxed) && plan.previous_impulses.has_value();
					if (use_quant) {
						const float fw = wanted.x, lm = wanted.y;
						const float major = std::max(std::abs(fw), std::abs(lm));
						const float minor = std::min(std::abs(fw), std::abs(lm));
						constexpr float q = .70710678118f;
						const float diagonal_time = major > .0001f ? minor / (q * major + (1.f - q) * minor) : 0.f;
						const float raw_duty = std::clamp(std::hypot(fw, lm), 0.f, 1.f);
						// Second-dump-audit 0x2d0840 / 0x2d1490: quantize partial braking
						// cutover onto the 1/64 subtick grid for cleaner CS2 movement stops.
						const float duty = (raw_duty > (1.f / 128.f) && raw_duty < (127.f / 128.f))
							? std::clamp(std::round(raw_duty * 64.f) * (1.f / 64.f), 1.f / 64.f, 63.f / 64.f)
							: raw_duty;
						const math::vector2 diagonal{ fw >= 0.f ? 1.f : -1.f, lm >= 0.f ? 1.f : -1.f };
						const math::vector2 axis = std::abs(fw) >= std::abs(lm) ? math::vector2{ diagonal.x, 0.f } : math::vector2{ 0.f, diagonal.y };
						const auto initial = major <= .0001f ? math::vector2{} : diagonal_time >= .99999f ? diagonal : axis;
						math::vector2 prev{ std::clamp(plan.previous_impulses->x, -1.f, 1.f), std::clamp(plan.previous_impulses->y, -1.f, 1.f) };
						std::array<proto::subtick_move_step, 8> schedule{};
						int count = 0;
						const auto emit = [&](float when, math::vector2 value) {
							auto& step = schedule[count++];
							step.set_when(when);
							step.set_analog_forward_delta(value.x - prev.x);
							step.set_analog_left_delta(value.y - prev.y);
							prev = value;
						};
						emit(0.f, initial);
						if (diagonal_time > .00001f && diagonal_time < .99999f) emit(duty * (1.f - diagonal_time), diagonal);
						if (major > .0001f && duty < .99999f) emit(duty, {});
						if (replace_command_steps(*base, command_binding.layout, command_binding.protobuf.functions, 0x618, 0x78, std::span{ schedule.data(), std::size_t(count) })) {
							base->set_forwardmove(prev.x);
							base->set_leftmove(prev.y);
							final_move = prev;
						}
					}
					const auto old=command.buttons.value;
					command.buttons.value=command_direction_buttons(old,final_move.x,final_move.y);
					command.buttons.changed|=(old^command.buttons.value)&0x618;
					changed=true;
				}
			}
			if (plan.duck) {
				constexpr auto duck=cstypes::command_buttons::in_duck;
				const auto old=command.buttons.value;
				const auto wanted=*plan.duck ? old|duck : old&~std::uint64_t(duck);
				if ((old^wanted)&duck) {
					proto::subtick_move_step edge{}; edge.set_when(0.f); edge.set_button(duck); edge.set_pressed(*plan.duck);
					if (replace_command_steps(*base,command_binding.layout,command_binding.protobuf.functions,duck,0,std::span{&edge,1})) {
						command.buttons.value=wanted; command.buttons.changed|=duck; changed=true;
					}
				}
			}
			return changed;
		}
		bool apply_antiaim_pose(features::combat::antiaim_transaction& tx, native_command& command,
			const math::vector3& source, const math::vector3& angles, bool on_ground, std::uint64_t actions,
			const entity_record& pawn, std::uintptr_t input, const std::optional<math::vector3>& assisted_world_movement)
		{
			const bool assisted = assisted_world_movement.has_value();
			const auto movement_offset=combat_offset({"C_BasePlayerPawn", "m_pMovementServices"});
			const auto movement=movement_offset ? memory::safe_read<std::uintptr_t>(pawn.object+movement_offset).value_or(0) : 0;
			struct direction_cache { std::uintptr_t pawn{}; int sequence{-1}; std::optional<std::uint64_t> previous; std::optional<math::vector3> impulses; std::optional<float> camera_yaw; };
			static direction_cache cache;
			if (cache.pawn!=pawn.object || cache.sequence!=command.number) {
				const auto buttons_offset=antiaim_schema().buttons;
				const auto impulse_offset=antiaim_schema().impulses;
				const auto buttons=movement && buttons_offset ? memory::safe_read<command_buttons>(movement+*buttons_offset) : std::nullopt;
				auto impulses=movement && impulse_offset ? memory::safe_read<math::vector3>(movement+*impulse_offset) : std::nullopt;
				if (impulses && (!std::isfinite(impulses->x) || !std::isfinite(impulses->y) || std::abs(impulses->x)>1.01f || std::abs(impulses->y)>1.01f)) {
					const auto forward_offset=antiaim_schema().forward;
					const auto left_offset=antiaim_schema().left;
					const auto forward=forward_offset ? memory::safe_read<float>(movement+*forward_offset) : std::nullopt;
					const auto left=left_offset ? memory::safe_read<float>(movement+*left_offset) : std::nullopt;
					if (forward && left && std::isfinite(*forward) && std::isfinite(*left) && std::abs(*forward)<=1.01f && std::abs(*left)<=1.01f)
						impulses=math::vector3{*forward,*left,0.f};
					else impulses=math::vector3{};
				}
				const auto camera=read_input_angles_object(input,command_binding.input.layout);
				cache={pawn.object,command.number,buttons ? std::optional<std::uint64_t>{buttons->value} : std::nullopt,impulses,camera ? std::optional<float>{camera->y} : std::nullopt};
			}
			const auto previous=cache.impulses;
			features::combat::antiaim_transaction::quantization q{previous.value_or(math::vector3{}), &command_binding.layout, &command_binding.protobuf.functions};
			if (assisted) {
				math::vector3 ref_f{}, ref_l{};
				math::helpers::angle_vectors_2d(source.y, ref_f, ref_l);
				math::vector2 w{ ref_f.dot(*assisted_world_movement), ref_l.dot(*assisted_world_movement) };
				const float m = std::hypot(w.x, w.y);
				if (m > 1.f) { w.x /= m; w.y /= m; }
				q.camera_movement = w;
				q.camera_yaw = source.y;
			} else if (command_binding.held_buttons) {
				const auto physical=memory::safe_read<std::uint64_t>(input+command_binding.held_buttons);
				if (physical) {
					q.camera_movement=math::vector2{
						float(bool(*physical & cstypes::command_buttons::in_forward))-float(bool(*physical & cstypes::command_buttons::in_back)),
						float(bool(*physical & cstypes::command_buttons::in_moveleft))-float(bool(*physical & cstypes::command_buttons::in_moveright))};
					q.camera_yaw=cache.camera_yaw;
				}
			}
			const bool quantized=(on_ground || assisted) && previous &&
				physics_ready.load(std::memory_order_relaxed) && quantized_movement.load(std::memory_order_relaxed);

			// Quantized movement needs the native subtick allocator and a valid
			// previous impulse.  Either can be unavailable for a single command
			// while the game is rebuilding its input history.  Do not leave the
			// command with its original view angles for that frame: the regular
			// movement path still applies the anti-aim pose and is transactionally
			// safe, while the next command can resume quantization.
			if (quantized) {
				// Prefer the server's quantized schedule. If the native allocator or
				// the current command's subtick storage is transiently unavailable,
				// retry this same pose without replacing subtick steps.
				if (tx.apply(command,source,angles,on_ground,actions,&q,cache.previous))
					return true;
				tx.rollback();
				return tx.apply(command,source,angles,on_ground,actions,nullptr,cache.previous);
			}
			return tx.apply(command,source,angles,on_ground,actions,nullptr,cache.previous);
		}
		int legit_history_index( const native_command& command )
		{
			const int count=command.message.input_history_size();
			if ( count <= 0 || count > 4096 ) return -1;
			const auto attack=command.buttons.value;
			const int index = (attack & cstypes::command_buttons::in_attack) && command.message.has_attack1_start_history_index() ? command.message.attack1_start_history_index()
				: (attack & cstypes::command_buttons::in_second_attack) && command.message.has_attack2_start_history_index() ? command.message.attack2_start_history_index() : -1;
			return index >= 0 && index < count ? index : count-1;
		}

		std::optional<features::combat::legit_shot_view> read_legit_shot_view( const native_command& command )
		{
			const auto& history = command.message.m_input_history;
			if ( history.m_current_size <= 0 || history.m_current_size > 64 || !repeated_valid(history) ) return {};
			const int index=legit_history_index(command);
			if ( index < 0 ) return {};
			const auto slot = reinterpret_cast<std::uintptr_t>( history.m_rep ) + sizeof(std::uintptr_t) * (index+1);
			const auto message = memory::safe_read<std::uintptr_t>( slot );
			if ( !message || memory::safe_read<std::uintptr_t>( *message ) != command_binding.layout.history_vtable ) return {};
			const auto entry = memory::safe_read<proto::input_history_entry>( *message + proto::message_impl_offset );
			if ( !entry ) return {};
			const auto view = reinterpret_cast<std::uintptr_t>( entry->m_view_angles );
			if ( memory::safe_read<std::uintptr_t>( view ) != command_binding.layout.angles_vtable ) return {};
			const auto angles = memory::safe_read<proto::msg_qangle>( view + proto::message_impl_offset );
			if ( !angles ) return {};
			const int tick = entry->has_player_tick_count() ? entry->player_tick_count() : 0;
			const float fraction = entry->has_player_tick_fraction() ? entry->player_tick_fraction() : 0.f;
			if ( tick <= 0 || !std::isfinite(fraction) || fraction < 0.f || fraction >= 1.f ) return {};
			features::combat::legit_shot_view result{{angles->m_x,angles->m_y,angles->m_z},tick,fraction,{},index};
			const auto position = reinterpret_cast<std::uintptr_t>(entry->m_shoot_position);
			if ( entry->has_shoot_position() && position &&
				memory::safe_read<std::uintptr_t>(position) == command_binding.protobuf.vector_vtable ) {
				if ( const auto value = memory::safe_read<proto::msg_vector>(position + proto::message_impl_offset) )
					result.position = math::vector3{value->m_x,value->m_y,value->m_z};
			}
			return result;
		}

		void note_legit_command_reject( int command, const char* reason )
		{
			static thread_local auto next=std::chrono::steady_clock::time_point{};
			const auto now=std::chrono::steady_clock::now();
			if ( now >= next ) {
				next=now+std::chrono::seconds(1);
				velocity::debug::log("[legit] command=%d rejected=%s",command,reason);
			}
		}

		bool apply_legit_shot_angles( native_command& command, const math::vector3& angles, std::optional<int> sample = {} )
		{
			if ( !std::isfinite(angles.x) || !std::isfinite(angles.y) || !std::isfinite(angles.z) ||
				angles.x < -89.f || angles.x > 89.f ) return false;
			auto& history = command.message.m_input_history;
			if ( history.m_current_size <= 0 || history.m_current_size > 4096 || !repeated_valid(history) ) return false;
			const int index=sample.value_or(legit_history_index(command));
			if ( index < 0 || index >= history.m_current_size ) return false;
			const auto slot = reinterpret_cast<std::uintptr_t>(history.m_rep) + sizeof(std::uintptr_t) * (index+1);
			const auto address = memory::safe_read<std::uintptr_t>(slot);
			if ( !address || memory::safe_read<std::uintptr_t>(*address) != command_binding.layout.history_vtable ) return false;
			const auto entry = memory::safe_read<proto::input_history_entry>(*address + proto::message_impl_offset);
			if ( !entry ) return false;
			const auto view = reinterpret_cast<std::uintptr_t>(entry->m_view_angles);
			if ( memory::safe_read<std::uintptr_t>(view) != command_binding.layout.angles_vtable ) return false;
			auto* output = proto::impl_ptr<proto::msg_qangle>(entry->m_view_angles);
			output->set_x(angles.x);
			output->set_y(angles.y);
			output->set_z(angles.z);
			return true;
		}

		void process_runtime_command( std::uintptr_t input, int slot, std::uintptr_t expected )
		{
			static std::uint64_t synthetic_attacks{}, command_owner{};
									static features::combat::quickpeek_logic quickpeek;
			if (!settings::g_combat.m_quickpeek.enabled.value) { quickpeek.reset(); features::combat::quickpeek_state::clear(); }
			const bool legit = features::combat::legit_enabled();
			if ( legit && !combat_bindings_ready() ) note_legit_command_reject(0,"combat bindings unavailable");
			const bool combat = legit || settings::g_combat.m_knifebot.enabled.value || settings::g_combat.m_zeusbot.enabled.value || settings::g_combat.m_ragebot.enabled.value || settings::g_combat.m_penetration_crosshair.enabled.value || settings::g_combat.m_antiaim.enabled.value || settings::g_combat.m_quickpeek.enabled.value || settings::g_combat.m_duckpeek.enabled.value;
			const bool history_chams = features::esp::player::wants_backtrack_history( );
			if ( slot != 0 || !expected || !command_bound.load( std::memory_order_acquire ) || ( !combat && !history_chams && !synthetic_attacks ) ) return;
			const auto layout = current_player_bindings( );
			const auto local = latest_local_player( );
			const auto entities = runtime_entities( );
			if ( !layout || !local || !local->alive( ) || !entities || memory::safe_read<std::uintptr_t>( input ) != command_binding.input.layout.vtable ) {
				return;
			}
			const auto owner = entities->by_handle( local->controller_handle ), pawn = entities->by_handle( local->pawn_handle );
			if ( !owner || !pawn || memory::safe_read<std::uintptr_t>( owner->object ) != layout->controller_vtable || memory::safe_read<std::uintptr_t>( pawn->object ) != layout->pawn_vtable || memory::safe_read<std::uint32_t>( owner->object + layout->pawn_handle ) != pawn->handle ) {
				return;
			}
			int stage{};
			const auto frame = read_current_command( command_binding.manager_storage, entities->handle_index( owner->handle ), command_binding.layout, &stage, expected );
			if ( !frame )
			{
								return;
			}
			static int sequence = -1;
			static std::optional<replay_shot> last_shot;
			static std::optional<replay_synthetic_buttons> last_synthetic;
			struct replay_legit {
				std::uint64_t owner;
				std::uintptr_t weapon;
				features::combat::legit_plan plan;
				math::vector3 source_view;
			};
			static std::optional<replay_legit> last_legit;
			struct replay_antiaim { int sequence; math::vector3 angles; bool on_ground; std::uint64_t actions; };
			static std::optional<replay_antiaim> last_antiaim;
			static combat_assist_plan last_assists;
			if ( command_owner != local->identity( ) ) { sequence = -1; synthetic_attacks = 0; last_shot.reset( ); last_synthetic.reset( ); last_legit.reset(); last_antiaim.reset(); last_assists={}; quickpeek.reset(); command_owner = local->identity( ); }
			if ( frame->sequence == sequence )
			{
				if ( legit && last_legit && last_legit->owner == local->identity() &&
					last_legit->weapon == features::combat::g_shared.ctx().weapon && !velocity::menu_open() )
				{
					bool replay_accepted=false;
					auto& replay = *reinterpret_cast<native_command*>(expected);
					command_checkpoint replay_checkpoint(replay);
					auto* replay_base = proto::impl_ptr<proto::base_usercmd_pb>(replay.message.m_base);
					const auto& plan = last_legit->plan;
					if ( replay_checkpoint.ready() && replay_base && replay_base->viewangles() &&
						(!plan.shot_angles || apply_legit_shot_angles(replay, *plan.shot_angles, plan.history_index)) )
					{
						if ( plan.camera ) {
							auto* view = replay_base->mutable_viewangles();
							view->set_x(plan.camera->x); view->set_y(plan.camera->y); view->set_z(plan.camera->z);
						}
						const auto* view = replay_base->viewangles();
						auto outgoing = *frame; outgoing.angles = {view->x(),view->y(),view->z()};
						if ( assign_command_crc(*replay_base, outgoing, command_binding.protobuf.functions) ) {
							replay_checkpoint.commit();
							replay_accepted=true;
							if ( plan.camera ) {
								reinterpret_cast<void (*)(std::uintptr_t,int,const math::vector3*)>(command_binding.input.setter)(input,0,&*plan.camera);
							} else if ( plan.shot_angles ) {
								saved_input_angles=last_legit->source_view; silent_hold=true;
								silent_owner=local->identity(); silent_started=std::chrono::steady_clock::now();
								(void)write_shot_input_angles(command_binding.input,input,*plan.shot_angles);
							}
							preserve_input_angles=true;
						}
					}
					if ( !replay_accepted ) { note_legit_command_reject(frame->sequence,"replay/history/CRC"); return; }
				}
				if (last_assists.duck || last_assists.world_movement) {
					auto& replay=*reinterpret_cast<native_command*>(expected);
					if (apply_combat_assists(replay,last_assists)) {
						auto* replay_base=proto::impl_ptr<proto::base_usercmd_pb>(replay.message.m_base);
						auto* pb=replay_base ? command_button_message(*replay_base,command_binding.layout,command_binding.protobuf.functions) : nullptr;
						if (pb && replay_base->viewangles()) {
							pb->set_buttonstate1(replay.buttons.value); pb->set_buttonstate2(replay.buttons.changed); pb->set_buttonstate3(replay.buttons.scroll);
							replay_base->m_has_bits.bits[0] |= 2;
							const auto* v=replay_base->viewangles(); auto outgoing=*frame; outgoing.angles={v->x(),v->y(),v->z()};
							outgoing.forward=replay_base->forwardmove(); outgoing.left=replay_base->leftmove();
							outgoing.protobuf_buttons=replay.buttons.value; outgoing.protobuf_changed=replay.buttons.changed; outgoing.protobuf_scroll=replay.buttons.scroll;
							assign_command_crc(*replay_base,outgoing,command_binding.protobuf.functions);
						}
					}
				}
			if ( last_synthetic && last_synthetic->sequence == sequence && !last_shot &&
				 (!last_synthetic->legit_trigger || (legit && !velocity::menu_open())) )
					( void )apply_replay_synthetic( *reinterpret_cast<native_command*>( expected ), *frame, *last_synthetic );
				const auto replay_weapon = features::combat::g_shared.ctx().weapon_type;
				const bool replay_melee = replay_weapon == cstypes::weapon_type::knife ||
					replay_weapon == cstypes::weapon_type::taser;
				if ( (!legit || replay_melee) &&
					 (settings::g_combat.m_ragebot.enabled.value || settings::g_combat.m_knifebot.enabled.value || settings::g_combat.m_zeusbot.enabled.value) &&
					 last_shot && last_shot->sequence == sequence &&
					 last_shot->owner == command_owner && last_shot->weapon == features::combat::g_shared.ctx().weapon )
				{
					const bool replay_private = settings::g_combat.m_ragebot.get_group(replay_weapon).silent.value ||
						settings::g_combat.m_antiaim.enabled.value || last_shot->hidden;
					if ( apply_replay_shot(*reinterpret_cast<native_command*>(expected),*frame,*last_shot,input,replay_private) && replay_private )
					{
						saved_input_angles=last_shot->camera; silent_hold=true;
						silent_owner=command_owner; silent_started=std::chrono::steady_clock::now();
						preserve_input_angles=true;
					}
				}
				else if (!legit && last_antiaim && last_antiaim->sequence == sequence && settings::g_combat.m_antiaim.enabled.value &&
					!((memory::safe_read<std::uint64_t>(input+command_binding.held_buttons).value_or(0) | frame->buttons) & cstypes::command_buttons::in_use)) {
					auto& command=*reinterpret_cast<native_command*>(expected);
					auto* base=proto::impl_ptr<proto::base_usercmd_pb>(command.message.m_base);
					const auto* current=base ? base->viewangles() : nullptr;
					const auto aa_flag_offset=combat_offset({"C_BaseEntity", "m_fFlags"});
					const auto aa_flags=aa_flag_offset ? memory::safe_read<std::uint32_t>(pawn->object+aa_flag_offset) : std::nullopt;
					const bool strafe_active = ( last_air_strafe_seq == sequence ||
						( strafe_aa_state.sequence == sequence && strafe_aa_state.applied ) ) &&
						!last_assists.world_movement.has_value();
					const bool replay_on_ground = strafe_active ? false
						: (aa_flags ? (*aa_flags & 1u) != 0 : last_antiaim->on_ground);
					auto replay_angles=last_antiaim->angles;
					if (!replay_on_ground && strafe_aa_state.sequence == sequence && strafe_aa_state.applied &&
						!last_assists.world_movement.has_value()) {
						replay_angles.y = strafe_aa_state.selected_yaw;
					}
					if (current) {
						features::combat::antiaim_transaction transaction;
						const math::vector3 source{current->x(),current->y(),current->z()};
						if (apply_antiaim_pose(transaction,command,source,replay_angles,replay_on_ground,last_antiaim->actions,*pawn,input,last_assists.world_movement)) {
							auto* buttons=command_button_message(*base,command_binding.layout,command_binding.protobuf.functions);
							auto outgoing=*frame; outgoing.angles=replay_angles;
							outgoing.forward=base->forwardmove(); outgoing.left=base->leftmove();
							outgoing.protobuf_buttons=command.buttons.value; outgoing.protobuf_changed=command.buttons.changed; outgoing.protobuf_scroll=command.buttons.scroll;
							if (buttons) { buttons->set_buttonstate1(command.buttons.value); buttons->set_buttonstate2(command.buttons.changed); buttons->set_buttonstate3(command.buttons.scroll); base->m_has_bits.bits[0] |= 2; }
							if (buttons && assign_command_crc(*base,outgoing,command_binding.protobuf.functions)) {
								transaction.commit(); preserve_input_angles=true;
							}
#if defined(VELOCITY_DEVELOPMENT)
							else {
								static thread_local auto next_replay_crc = std::chrono::steady_clock::time_point{};
								const auto now = std::chrono::steady_clock::now();
								if (now >= next_replay_crc) {
									next_replay_crc = now + std::chrono::milliseconds(100);
									velocity::debug::log("[aa-diag] replay_crc_failed seq=%d buttons=%d", frame->sequence, int(buttons != nullptr));
								}
							}
#endif
						}
#if defined(VELOCITY_DEVELOPMENT)
						else {
							static thread_local auto next_replay_pose = std::chrono::steady_clock::time_point{};
							const auto now = std::chrono::steady_clock::now();
							if (now >= next_replay_pose) {
								next_replay_pose = now + std::chrono::milliseconds(100);
								const auto& r = transaction.last_reject();
								velocity::debug::log("[aa-diag] replay_pose_failed seq=%d reason=%s a=%d b=%d mask=%#llx v=%.3f", frame->sequence, r.reason, r.a, r.b, static_cast<unsigned long long>(r.mask), r.value);
							}
						}
#endif
					}
					}
				return;
			}
			last_shot.reset( );
			last_synthetic.reset( );
			last_legit.reset();
			last_antiaim.reset();
			last_assists={};
			sequence = frame->sequence;
			{
			}
			if ( ( combat || history_chams || synthetic_attacks ) && combat_bindings_ready( ) )
			{
				ensure_shared_combat_updated( local->identity( ), frame->sequence );
				if ( (!legit && settings::g_combat.m_ragebot.enabled.value) || settings::g_combat.m_knifebot.enabled.value || settings::g_combat.m_zeusbot.enabled.value || history_chams )
					features::combat::g_shared.lc( ).run( reinterpret_cast<const native_command*>( expected ) );
				if ( combat || synthetic_attacks )
				{
					auto& command = *reinterpret_cast<native_command*>( expected );
					command_checkpoint checkpoint(command);
					if (!checkpoint.ready()) {
						if (legit) note_legit_command_reject(frame->sequence,"checkpoint");
						return;
					}
					bool command_accepted=false;
					struct rejected_shot_guard {
						bool& accepted;
						native_command& command;
						~rejected_shot_guard() {
							if (!accepted && features::combat::g_rage.is_firing_this_tick()) {
								features::misc::g_shot_logs.commit(command.number,false);
								features::combat::g_rage.confirm_fire(false);
								silent_hold=false; saved_input_angles.reset(); preserve_input_angles=false;
							}
						}
					} cancel_unaccepted{command_accepted,command};
					const auto camera_view = (silent_hold && saved_input_angles)
						? *saved_input_angles
						: read_input_angles_object(input,command_binding.input.layout).value_or(frame->angles);
					const auto shot_pose = !legit && settings::g_combat.m_antiaim.hide_shots.value
						? antiaim_direction( camera_view, *local, *pawn, *entities, *layout ) : std::nullopt;
					features::combat::g_rage.on_create_move( &command, camera_view, !legit,
						shot_pose ? std::optional{ shot_pose->angles } : std::nullopt );
					constexpr auto attacks = cstypes::command_buttons::in_attack | cstypes::command_buttons::in_second_attack;
					auto* base = proto::impl_ptr<proto::base_usercmd_pb>( command.message.m_base );
					const auto firing = features::combat::g_rage.is_firing_this_tick( );
					const auto physical_input = memory::safe_read<std::uint64_t>( input + command_binding.held_buttons ).value_or( frame->buttons );
					auto legit_plan = legit && !firing && base
						? features::combat::plan_legit_command( command, *local, *entities, *pawn, *owner, camera_view,
							read_legit_shot_view(command), physical_input )
						: features::combat::legit_plan{};
					const std::uint64_t legit_button = legit_plan.secondary ? cstypes::command_buttons::in_second_attack : cstypes::command_buttons::in_attack;
					const bool legit_trigger = legit_plan.attack && frame->history > 0 &&
						( features::combat::g_shared.ctx().item_def_idx == 64 || !( synthetic_attacks & legit_button ) );
					if ( legit_trigger ) {
						command.buttons.value |= legit_button;
						if ( legit_plan.secondary ) command.message.set_attack2_start_history_index(frame->history-1);
						else command.message.set_attack1_start_history_index(frame->history-1);
					}
					if ( legit_plan.cock_revolver ) command.buttons.value |= cstypes::command_buttons::in_attack;
					const bool legit_history_applied = legit_plan.shot_angles.has_value();
					if ( legit_history_applied && !legit_plan.history_index ) legit_plan.history_index=legit_history_index(command);
					if ( legit_history_applied && !apply_legit_shot_angles(command, *legit_plan.shot_angles, legit_plan.history_index) ) {
						note_legit_command_reject(frame->sequence,"firing history unavailable"); return;
					}
					bool legit_camera_applied = false;
					if ( legit_plan.camera && !legit_trigger )
					{
						if ( auto* view = base->mutable_viewangles() ) {
							view->set_x(legit_plan.camera->x); view->set_y(legit_plan.camera->y); view->set_z(legit_plan.camera->z);
							legit_camera_applied=true;
						}
					}
					const auto movement=memory::safe_read<std::uintptr_t>(pawn->object+combat_offset({"C_BasePlayerPawn","m_pMovementServices"})).value_or(0);
					const auto pre=movement ? systems::prediction::capture_prestate(pawn->object,movement) : std::nullopt;
					const bool on_ground=pre && (pre->flags&1u);
					if (settings::g_combat.m_duckpeek.enabled.value && pre && !local->in_freezetime && !local->in_cinematic) {
						last_assists.duck=!(features::combat::g_rage.should_release_duck_for_shot() && !features::combat::g_rage.duckpeek_wants_reduck());
						if (*last_assists.duck && features::combat::g_rage.duckpeek_wants_reduck()) features::combat::g_rage.clear_duckpeek_reduck();
					}
					const auto& weapon=features::combat::g_shared.ctx();
					const bool valid_peek=pre && weapon.valid && weapon.weapon_type>=cstypes::weapon_type::pistol && weapon.weapon_type<=cstypes::weapon_type::lmg;
					const bool on_key=settings::g_combat.m_quickpeek.retreat_mode.value==settings::combat::quickpeek::retreat_type::on_key;
					const auto shot=firing || ((frame->buttons & cstypes::command_buttons::in_attack) && features::combat::g_shared.can_shoot(&command,owner->object,true) && !features::combat::g_rage.is_cocking_revolver());
					const auto physical_buttons=memory::safe_read<std::uint64_t>(input+command_binding.held_buttons).value_or(frame->buttons);
					const auto peek=quickpeek.update({settings::g_combat.m_quickpeek.enabled.value,valid_peek,on_key,on_ground,shot,physical_buttons,pre ? pre->origin : math::vector3{},pre ? pre->networked_velocity : math::vector3{},frame->angles.y});
					if (peek.active) features::combat::quickpeek_state::publish(peek.anchor,peek.returning);
					else features::combat::quickpeek_state::clear();
					if (!firing && peek.movement) {
						math::vector3 forward{},left{}; math::helpers::angle_vectors_2d(frame->angles.y,forward,left);
						last_assists.world_movement=forward*peek.movement->x+left*peek.movement->y;
					}
					if (!firing && pre && (features::combat::g_rage.should_stop() || legit_plan.want_stop)) {
						const auto stop_options = features::combat::autostop::for_weapon(weapon.weapon_type);
						const bool ready = features::combat::g_shared.can_shoot(&command,owner->object);
						if (features::combat::g_shared.can_shoot(&command,owner->object,false) &&
							features::combat::autostop::allows_stop(ready,stop_options)) {
							static thread_local std::optional<std::uint32_t> duck_off;
							if (!duck_off) duck_off = systems::schemas::try_lookup("CCSPlayer_MovementServices",fnv1a::runtime_hash("m_flDuckAmount"));
							const float duck = duck_off && movement ? memory::safe_read<float>(movement + *duck_off).value_or(0.f) : 0.f;
							const auto stop = features::combat::autostop::movement(*pre,
								{pre->networked_velocity,weapon.weapon_max_speed,on_ground,weapon.is_scoped},
								features::combat::autostop::for_weapon(weapon.weapon_type),
								latest_convars(),duck,last_assists.duck.value_or(false));
							if (stop) last_assists.world_movement = *stop;
							static auto next_stop_log = std::chrono::steady_clock::time_point{};
							const auto now = std::chrono::steady_clock::now();
							if (now >= next_stop_log) {
								next_stop_log = now + std::chrono::seconds(1);
								velocity::debug::log("[autostop] command=%d weapon=%u rage=%d trigger=%d ready=%d ground=%d full=%d between=%d speed=%.2f target=%.2f planned=%d",
									command.number,unsigned(weapon.item_def_idx),int(features::combat::g_rage.should_stop()),int(legit_plan.want_stop),
									int(ready),int(on_ground),int(stop_options.full_stop),int(stop_options.between_shots),pre->networked_velocity.length_2d(),
									features::combat::autostop::target_speed({pre->networked_velocity,weapon.weapon_max_speed,on_ground,weapon.is_scoped},stop_options),int(stop.has_value()));
							}
						}
					}
					if (last_assists.world_movement) {
						last_assists.reference_angles = camera_view;
						last_assists.on_ground = on_ground;
						if (pre) {
							auto prev_imp = pre->last_movement_impulses;
							if (!std::isfinite(prev_imp.x) || !std::isfinite(prev_imp.y) || std::abs(prev_imp.x) > 1.01f || std::abs(prev_imp.y) > 1.01f) {
								prev_imp = {};
							}
							last_assists.previous_impulses = prev_imp;
						}
					}
					const bool assists_applied=apply_combat_assists(command,last_assists);

					features::combat::antiaim_transaction antiaim_tx;
					std::optional<features::combat::antiaim_logic::result> antiaim;
					auto antiaim_action_mask = std::uint64_t{cstypes::command_buttons::in_use};
					const auto& aa_weapon = features::combat::g_shared.ctx();
					bool grenade_throwing = false;
					if (aa_weapon.weapon_type == cstypes::weapon_type::grenade && aa_weapon.weapon) {
						const auto pin = antiaim_schema().pin;
						const auto throw_time = antiaim_schema().throw_time;
						const auto pulled = pin ? memory::safe_read<std::uint8_t>(aa_weapon.weapon + *pin) : std::nullopt;
						const auto time = throw_time ? memory::safe_read<float>(aa_weapon.weapon + *throw_time) : std::nullopt;
						grenade_throwing = !pulled || *pulled > 1 || !time || !std::isfinite(*time) || *time > 0.f || (*pulled && !(command.buttons.value & attacks));
						if (base && repeated_valid(base->m_subtick_moves)) for (int i = 0; i < base->subtick_moves_size(); ++i) {
							const auto* step = base->mutable_subtick_moves(i);
							if (step && (step->button() & attacks) && !step->pressed()) grenade_throwing = true;
						}
					} else {
						// Preparing a revolver is a held synthetic trigger, not a shot.
						// Preserve manual fire suppression and the actual firing tick.
						const bool synthetic_cock = aa_weapon.item_def_idx == 64 && features::combat::g_rage.is_cocking_revolver() && !(physical_buttons & cstypes::command_buttons::in_attack);
						if (!synthetic_cock && (features::combat::g_shared.can_shoot(&command, owner->object, true) || aa_weapon.weapon_type == cstypes::weapon_type::knife))
							antiaim_action_mask |= cstypes::command_buttons::in_attack;
						if (aa_weapon.weapon_type == cstypes::weapon_type::knife || aa_weapon.item_def_idx == 64)
							antiaim_action_mask |= cstypes::command_buttons::in_second_attack;
					}
					if (!legit && !firing && !grenade_throwing &&
						!((command.buttons.value | physical_buttons) & antiaim_action_mask) &&
						settings::g_combat.m_antiaim.enabled.value)
						antiaim = shot_pose ? shot_pose : antiaim_direction(camera_view, *local, *pawn, *entities, *layout);

					const auto aa_flag_offset=combat_offset({"C_BaseEntity", "m_fFlags"});
					const auto aa_flags=antiaim && aa_flag_offset ? memory::safe_read<std::uint32_t>(pawn->object+aa_flag_offset) : std::nullopt;
					const bool aa_on_ground = last_air_strafe_seq == frame->sequence ? false : ( aa_flags && ( *aa_flags & 1u ) );
					if (antiaim && !aa_on_ground && strafe_aa_state.sequence == frame->sequence && strafe_aa_state.applied &&
						!last_assists.world_movement.has_value()) {
						antiaim->angles.y = strafe_aa_state.selected_yaw;
					}
					const auto aa_source_angles = last_assists.reference_angles.value_or(frame->angles);
					const bool antiaim_applied=antiaim && aa_flags && apply_antiaim_pose(antiaim_tx,command,aa_source_angles,antiaim->angles,aa_on_ground,antiaim_action_mask,*pawn,input,last_assists.world_movement);
					const bool reverted_strafe_aa=!antiaim && !firing && !assists_applied &&
						strafe_aa_state.sequence == frame->sequence && strafe_aa_state.applied &&
						antiaim_tx.apply(command,frame->angles,camera_view,false,0);
					if ( !legit && settings::g_combat.m_antiaim.enabled.value && !firing && !grenade_throwing &&
						 !( ( command.buttons.value | physical_buttons ) & antiaim_action_mask ) && !antiaim_applied )
					{
						// Keep later failures observable: startup can consume a fixed log quota
						// before the player is alive or the weapon has been discovered.
						static auto next_report = std::chrono::steady_clock::time_point{};
						const auto now = std::chrono::steady_clock::now();
						if ( now >= next_report ) {
							next_report = now + std::chrono::seconds( 5 );
							const auto move_offset = antiaim_schema().move_type;
							const auto move = move_offset ? memory::safe_read<std::uint8_t>( pawn->object + *move_offset ) : std::nullopt;
							velocity::debug::log( "[warning] anti-aim command skipped | sequence: %d | direction: %d | flags: %d | alive: %d | freeze: %d | cinematic: %d | weapon_valid: %d | weapon: %d | weapon_type: %d | move: %d | eye: %d | camera_finite: %d", frame->sequence, int( bool( antiaim ) ), int( bool( aa_flags ) ), int( local->alive() ), int( local->in_freezetime ), int( local->in_cinematic ), int( aa_weapon.valid ), int( bool( aa_weapon.weapon ) ), int( aa_weapon.weapon_type ), move ? int( *move ) : -1, int( bool( read_eye_position( *pawn ) ) ), int( std::isfinite( camera_view.x ) && std::isfinite( camera_view.y ) ) );
						}
#if defined(VELOCITY_DEVELOPMENT)
						if ( antiaim && aa_flags )
						{
							static thread_local auto next_pose_diag = std::chrono::steady_clock::time_point{};
							if ( now >= next_pose_diag )
							{
								next_pose_diag = now + std::chrono::milliseconds( 100 );
								const auto& r = antiaim_tx.last_reject( );
								velocity::debug::log(
									"[aa-diag] pose_failed seq=%d reason=%s a=%d b=%d mask=%#llx v=%.3f flags=%#x g=%d cmd_btn=%#llx phys_btn=%#llx act=%#llx subticks=%d history=%d impulse=%d q_ready=%d q_mode=%d",
									frame->sequence, r.reason, r.a, r.b, static_cast<unsigned long long>( r.mask ),
									r.value, *aa_flags, int( aa_on_ground ),
									static_cast<unsigned long long>( command.buttons.value ),
									static_cast<unsigned long long>( physical_buttons ),
									static_cast<unsigned long long>( antiaim_action_mask ),
									base ? base->subtick_moves_size( ) : -1, command.message.input_history_size( ),
									base ? int( base->m_impulse ) : -1,
									int( physics_ready.load( std::memory_order_relaxed ) ),
									int( quantized_movement.load( std::memory_order_relaxed ) ) );
							}
						}
#endif
					}

					const auto& silent_cfg = settings::g_combat.m_ragebot.get_group( features::combat::g_shared.ctx( ).weapon_type );
					const bool private_shot=silent_cfg.silent.value || settings::g_combat.m_antiaim.enabled.value || features::combat::g_rage.hides_shot();
					if ( firing && private_shot )
					{
						saved_input_angles = camera_view;
						silent_hold = true;
						silent_owner = local->identity( );
						silent_started = std::chrono::steady_clock::now( );
						preserve_input_angles = true;
					}
					if ( private_shot )
					{
						// The view was captured above, before rage wrote the aim angles.
					}
					else if ( silent_hold )
					{
						silent_hold = false;
						saved_input_angles.reset( );
					}
					const auto owned = command.buttons.value & attacks & ~frame->buttons;
					const auto edges = ( synthetic_attacks ^ owned ) & ~frame->buttons;
					command.buttons.changed |= edges;
					// Track the synthetic trigger state every frame, including the release
					// ticks between shots. Otherwise the next press of a semi-automatic
					// weapon produces no subtick edge and the server ignores the shot.
					const bool commit = firing || legit_history_applied || legit_camera_applied || antiaim_applied || reverted_strafe_aa || assists_applied || command.buttons.value != frame->buttons || command.buttons.changed != frame->changed;
					if ( commit )
					{
						const auto functions = command_binding.protobuf.functions;
						auto* buttons = base ? command_button_message( *base, command_binding.layout, functions ) : nullptr;
						const auto* angles = base ? base->viewangles( ) : nullptr;
						if ( buttons && angles && std::isfinite( angles->x( ) ) && std::isfinite( angles->y( ) ) )
						{
							for ( const auto button : { cstypes::command_buttons::in_attack, cstypes::command_buttons::in_second_attack } )
							{
								if ( !( edges & button ) ) continue;
								float time = 0.f;
								bool synced_history_time = false;
								if ( firing && ( owned & button ) && command.message.input_history_size( ) > 0 )
								{
									const int idx = ( button == cstypes::command_buttons::in_second_attack && command.message.has_attack2_start_history_index( ) )
										? command.message.attack2_start_history_index( )
										: ( command.message.has_attack1_start_history_index( ) ? command.message.attack1_start_history_index( ) : command.message.input_history_size( ) - 1 );
									if ( idx >= 0 && idx < command.message.input_history_size( ) )
									{
										if ( const auto* h = command.message.mutable_input_history( idx );
											 h && h->has_player_tick_fraction( ) && std::isfinite( h->player_tick_fraction( ) ) )
										{
											time = std::clamp( h->player_tick_fraction( ), 0.f, 1.f );
											synced_history_time = true;
										}
									}
								}
								if ( !synced_history_time && base->m_subtick_moves.m_current_size )
								{
									const auto* last = base->mutable_subtick_moves( base->m_subtick_moves.m_current_size - 1 );
									if ( last ) time = std::clamp( last->when( ), 0.f, 1.f );
								}
								auto* edge = acquire_command_step( base->m_subtick_moves, command_binding.layout, functions );
								if ( !edge )
								{
									command.buttons.value = frame->buttons; command.buttons.changed = frame->changed; command.buttons.scroll = frame->scroll;
									if ( auto* view = base->mutable_viewangles( ) ) { view->set_x( frame->angles.x ); view->set_y( frame->angles.y ); view->set_z( frame->angles.z ); }
									return;
								}
								edge->set_button( button ); edge->set_pressed( ( owned & button ) != 0 ); edge->set_when( time );
								// Keep m_subtick_moves monotonically ordered by `when` so CS2 processes
								// movement and attack subticks in chronological order.
								if ( base->m_subtick_moves.m_rep && base->m_subtick_moves.m_current_size > 1 )
								{
									auto** elems = base->m_subtick_moves.m_rep->elements;
									for ( int pos = base->m_subtick_moves.m_current_size - 1; pos > 0; --pos )
									{
										const auto* prev = proto::impl_ptr<proto::subtick_move_step>( elems[ pos - 1 ] );
										const auto* curr = proto::impl_ptr<proto::subtick_move_step>( elems[ pos ] );
										if ( !prev || !curr || prev->when( ) <= curr->when( ) ) break;
										std::swap( elems[ pos - 1 ], elems[ pos ] );
									}
								}
							}
							auto outgoing = *frame;
							// Rage modifies the native button state after the command was
							// read. Serialize that modified state into protobuf as well;
							// otherwise the diagnostic/native command shows attack=1 while
							// the command sent to the server still contains the old buttons.
							buttons->set_buttonstate1( command.buttons.value );
							buttons->set_buttonstate2( command.buttons.changed );
							buttons->set_buttonstate3( command.buttons.scroll );
							base->m_has_bits.bits[ 0 ] |= 2;
							outgoing.protobuf_buttons = command.buttons.value;
							outgoing.protobuf_changed = command.buttons.changed;
							outgoing.protobuf_scroll = command.buttons.scroll;
							outgoing.forward = base->forwardmove( );
							outgoing.left = base->leftmove( );
							outgoing.angles = { angles->x( ), angles->y( ), angles->z( ) };
							bool committed = assign_command_crc( *base, outgoing, functions );
							if ( !committed && (legit_history_applied || legit_camera_applied || legit_trigger) )
								note_legit_command_reject(frame->sequence,"CRC");
							if ( firing && committed )
							{
								const auto native_before=read_input_angles_object(input,command_binding.input.layout);
								const auto& expected_angles = features::combat::g_rage.pending_angles();
								if ( private_shot || (expected_angles && expected_angles->history.z != 0.f) )
								{
									// A private shot or nonzero shot roll needs the active input record.
									math::vector3 shot_angles = outgoing.angles;
									if ( command.message.input_history_size( ) > 0 )
									{
										if ( const auto* history = command.message.mutable_input_history( command.message.input_history_size( ) - 1 );
											history && history->view_angles( ) )
										{
											const auto* view = history->view_angles( );
											shot_angles = { view->x( ), view->y( ), view->z( ) };
										}
									}
									const bool wrote = write_shot_input_angles( command_binding.input, input, shot_angles );
									if ( expected_angles && !wrote )
									{
										const auto count = memory::safe_read<int>(input + command_binding.input.layout.count);
										// With no active record the protobuf is the shot-angle carrier.
										// A live record that failed its readback may carry a stale ray.
										if ( count && *count > 0 && *count <= 4096 )
										{
											committed = false;
											velocity::debug::log("[rage] rejected command=%d reason=native-shot-angles",command.number);
										}
									}
								}
								else
								{
									auto camera_angles = outgoing.angles;
									if ( command.message.input_history_size( ) > 0 ) { const auto* h = command.message.mutable_input_history( command.message.input_history_size( ) - 1 ); if ( h && h->view_angles( ) ) { const auto* v = h->view_angles( ); camera_angles = { v->x( ), v->y( ), v->z( ) }; } }
									camera_angles.z = 0.f;
									reinterpret_cast<void ( * )( std::uintptr_t, int, const math::vector3* )>( command_binding.input.setter )( input, 0, &camera_angles );
								}
								if ( const auto& expected = expected_angles; committed && expected ) {
									auto* sample=command.message.mutable_input_history(command.message.input_history_size()-1);
									auto* shot_view=sample ? sample->mutable_view_angles() : nullptr;
									auto* base_view=base->mutable_viewangles();
									if ( !base_view || !shot_view ) committed=false;
									else if ( features::combat::restore_shot_angles(*base_view,*shot_view,*expected) ) {
										outgoing.angles=expected->base;
										committed=assign_command_crc(*base,outgoing,functions);
									}
#if defined(VELOCITY_DEVELOPMENT)
									static thread_local auto next_shot_diag=std::chrono::steady_clock::time_point{};
									const auto now=std::chrono::steady_clock::now();
									if ( now>=next_shot_diag ) {
										next_shot_diag=now+std::chrono::milliseconds(250);
										velocity::debug::log("[shot-pose] command=%d requested=%d hidden=%d committed=%d base=%.3f,%.3f shot=%.3f,%.3f",
											command.number,int(settings::g_combat.m_antiaim.hide_shots.value),int(expected->hidden),int(committed),
											expected->base.x,expected->base.y,expected->history.x,expected->history.y);
									}
#endif
								}
								if ( !committed && native_before )
									reinterpret_cast<void (*)(std::uintptr_t,int,const math::vector3*)>(command_binding.input.setter)(input,0,&*native_before);
							}
							if (committed) { checkpoint.commit(); command_accepted=true; }
							if ( committed && (legit_camera_applied || legit_history_applied) ) {
								last_legit=replay_legit{local->identity(),features::combat::g_shared.ctx().weapon,legit_plan,camera_view};
								if ( legit_camera_applied ) {
									silent_hold=false; saved_input_angles.reset();
									reinterpret_cast<void (*)(std::uintptr_t,int,const math::vector3*)>(command_binding.input.setter)(input,0,&*legit_plan.camera);
								} else if ( legit_plan.shot_angles ) {
									saved_input_angles=camera_view; silent_hold=true;
									silent_owner=local->identity(); silent_started=std::chrono::steady_clock::now();
									(void)write_shot_input_angles(command_binding.input,input,*legit_plan.shot_angles);
								}
								preserve_input_angles=true;
							}
							if (!committed && firing) { silent_hold=false; saved_input_angles.reset(); preserve_input_angles=false; }

#if defined(VELOCITY_DEVELOPMENT)
							if ( antiaim_applied && !committed )
								velocity::debug::log( "[aa-diag] crc_failed seq=%d", frame->sequence );
#endif
							if (antiaim_applied && committed) {
								antiaim_tx.commit(); last_antiaim=replay_antiaim{frame->sequence,antiaim->angles,aa_on_ground,antiaim_action_mask};
								features::combat::antiaim_state::publish(antiaim->indicator_yaw);
								preserve_input_angles=true;
							} else if (reverted_strafe_aa && committed) {
								antiaim_tx.commit();
							}
							if ( committed && legit_trigger )
							{
								auto& shared = features::combat::g_shared;
								const auto offset = combat_offset({ "CBasePlayerController", "m_nTickBase" });
								if ( const auto tick = offset ? memory::safe_read<int>( owner->object + offset ) : std::nullopt )
									shared.last_shoot_tick() = *tick;
								shared.last_fire_time() = shared.ctx().current_time;
							}
							if ( committed && !firing && ( owned || edges ) )
								last_synthetic = replay_synthetic_buttons{ frame->sequence, owned | edges, command.buttons.value, command.buttons.changed, command.buttons.scroll, edges, legit_trigger };
							if ( firing ) features::misc::g_shot_logs.commit( command.number, committed );
							if ( firing ) features::combat::g_rage.confirm_fire(committed);

							reinterpret_cast<std::size_t ( * )( std::uintptr_t )>( command_binding.command_size )( expected + proto::message_impl_offset );
							if ( firing && committed )
							{
								last_shot = capture_replay_shot( command, command_owner, features::combat::g_rage.pending_attack(), camera_view );

							}

						}
					}
					if (command_accepted) synthetic_attacks = owned;
				}
			}
		}

		void process_movement_command( std::uintptr_t input, int slot, bool active, std::uintptr_t expected = 0 )
		{
			if ( !command_bound.load(std::memory_order_acquire) || !movement_schema_ready.load(std::memory_order_acquire) ) return;
			float speed = requested_speed.load( std::memory_order_acquire );
			const bool bunnyhop = requested_bhop.load( std::memory_order_acquire );
			const bool fastladder = requested_fastladder.load( std::memory_order_acquire );
			const bool edgejump = requested_edgejump.load( std::memory_order_acquire );
			const bool edgestop = requested_edgestop.load( std::memory_order_acquire );
			const bool jumpbug = requested_jumpbug.load( std::memory_order_acquire );
			const auto edgebug = requested_edgebug.load( std::memory_order_acquire );
			const auto strafe_options = requested_strafe.load( std::memory_order_acquire );
			const auto strafe = (strafe_options & 3) ? strafe_options : 0;
			if ( ( speed <= 0 && !bunnyhop && !fastladder && !edgejump && !edgestop &&
				   !jumpbug && !edgebug && !strafe &&
				   !settings::g_movement.pixel_surf.value && !settings::g_movement.slidewalk.value &&
				   !settings::g_movement.fast_stop.value && !settings::g_movement.fireman.value ) ||
				 slot != 0 )
			{
				return;
			}

			const auto key = context.load( std::memory_order_acquire ), base = command_binding.base;
			if ( !key || !base ||
				 memory::safe_read<std::uintptr_t>( input ) != command_binding.input.layout.vtable )
			{
				return;
			}

			const auto entities = runtime_entities( );
			if ( !entities )
			{
				return;
			}

			const auto owner = entities->by_handle( std::uint32_t( key >> 32 ) ),
					   pawn = entities->by_handle( std::uint32_t( key ) );
			const auto player = current_player_bindings();
			const auto local = latest_local_player();
			if ( !owner || !pawn || !player || !local || local->identity() != key ||
				 memory::safe_read<std::uintptr_t>( owner->object ) != player->controller_vtable ||
				 memory::safe_read<std::uintptr_t>( pawn->object ) != player->pawn_vtable ||
				 memory::safe_read<std::uint32_t>( owner->object + player->pawn_handle ) != pawn->handle )
			{
				return;
			}

			const auto controller_index = entities->handle_index( owner->handle );
			int stage = 0;
			const auto frame =
				read_current_command( command_binding.manager_storage, controller_index,
									  native_layout( base ), &stage, expected );
			if ( !frame )
			{
								return;
			}

			if ( !expected )
			{
				const auto manager = memory::safe_read<std::uintptr_t>( command_binding.manager_storage ).value_or( 0 );
				const auto ring = manager
					? memory::safe_read<std::uintptr_t>( manager + ( controller_index - 1 ) * 8 ).value_or( 0 )
					: 0;
				if ( !ring ) return;
				expected = ring + std::size_t( frame->sequence % command_binding.layout.ring.count ) * command_binding.layout.ring.stride;
			}
			if ( expected )
			{
				const auto manager =
					memory::safe_read<std::uintptr_t>( command_binding.manager_storage )
						.value_or( 0 );
				const auto ring =
					manager ? memory::safe_read<std::uintptr_t>( manager + ( controller_index - 1 ) * 8 )
								  .value_or( 0 )
							: 0;
				if ( !ring || expected != ring + std::size_t( frame->sequence % command_binding.layout.ring.count ) * command_binding.layout.ring.stride )
				{
					return;
				}
			}

			const auto again = entities->by_handle( owner->handle ), pawn_again = entities->by_handle( pawn->handle );
			if ( !again || !pawn_again || again->object != owner->object || pawn_again->object != pawn->object ||
				 context.load( std::memory_order_acquire ) != key )
			{
				return;
			}

						const auto native_buttons =
				memory::safe_read<std::uint64_t>( input + command_binding.held_buttons ).value_or( 0 );
			const auto physical_buttons = systems::input::capture_movement_buttons(
				*frame, native_buttons, bunnyhop || jumpbug || edgebug || settings::g_movement.pixel_surf.value, ( strafe & 3 ) != 0 );
			const auto fall_buttons = ( physical_buttons & ~std::uint64_t{ 6 } ) | ( native_buttons & 6 );

			if ( speed > 0 )
			{
				( void )apply_slowwalk( base, *entities, *owner, *pawn, *frame, speed );
			}

			const auto type = memory::safe_read<std::uint8_t>( pawn->object + move_type );
			if ( !type )
			{
				return;
			}
			static systems::movement_mode_tracker modes;
			const bool mode_changed = modes.update( pawn->object, pawn->handle, frame->sequence, *type );

			const bool pixelsurf = settings::g_movement.pixel_surf.value;
			const bool texturebug_on = settings::g_movement.texturebug.value;
			const bool risebug_on = settings::g_movement.risebug.value;
			const bool headsurf_on = settings::g_movement.head_surf.value;
			const bool pixelsurf_active = pixelsurf && !mode_changed && expected &&
										  apply_fall_assist( base, *pawn, *reinterpret_cast<native_command*>( expected ),
															 *frame, fall_buttons, 0xffffffffu );
			const bool texturebug_active = texturebug_on && !pixelsurf_active && !mode_changed && expected &&
										   apply_fall_assist( base, *pawn, *reinterpret_cast<native_command*>( expected ),
															  *frame, fall_buttons, 0xfffffffeu );
			const bool risebug_active = risebug_on && !pixelsurf_active && !texturebug_active && !mode_changed && expected &&
										apply_fall_assist( base, *pawn, *reinterpret_cast<native_command*>( expected ),
														   *frame, fall_buttons, 0xfffffffdu );
			const bool headsurf_active = headsurf_on && !pixelsurf_active && !texturebug_active && !risebug_active && !mode_changed && expected &&
										 apply_fall_assist( base, *pawn, *reinterpret_cast<native_command*>( expected ),
															*frame, fall_buttons, 0xfffffffcu );
			const bool wall_tech_active = pixelsurf_active || texturebug_active || risebug_active || headsurf_active;
			const bool edgebug_active = edgebug && !wall_tech_active && !mode_changed && expected &&
										apply_fall_assist( base, *pawn, *reinterpret_cast<native_command*>( expected ),
														   *frame, fall_buttons, edgebug );
			const bool edge_active = ( edgejump || edgestop ) && !wall_tech_active && !edgebug_active && expected &&
				apply_edges( base, *pawn, *reinterpret_cast<native_command*>( expected ), *frame, edgejump, edgestop );
			bool jumpbug_preparing = false;
			std::optional<float> jumpbug_release;
			const bool jumpbug_active = jumpbug && !wall_tech_active && !edge_active && !edgebug_active && expected &&
										apply_fall_assist( base, *pawn, *reinterpret_cast<native_command*>( expected ),
														   *frame, physical_buttons, 0, &jumpbug_preparing, &jumpbug_release );

			bool bhop_active = false;
			if ( bunnyhop && expected && !wall_tech_active && !edge_active && !edgebug_active && !jumpbug_active )
			{
				bhop_active = apply_bhop( base, *pawn, *reinterpret_cast<native_command*>( expected ), *frame,
										  physical_buttons );
			}
			if ( expected )
			{
				const auto mov_svc = memory::safe_read<std::uintptr_t>( pawn->object + movement_services ).value_or( 0 );
				if ( mov_svc )
				{
					if ( const auto snap = systems::prediction::capture_prestate( pawn->object, mov_svc ) )
					{
						const float g_val = bhop_gravity.load( std::memory_order_relaxed );
						features::movement::feedback::observe_tick(
							frame->sequence, ( snap->flags & 1u ) != 0, snap->networked_origin,
							snap->networked_velocity, g_val > 0.f ? g_val : 800.f,
							features::movement::edgebug::holds_lock( ),
							features::movement::pixel_surf::is_surfing( ),
							jumpbug_active, bhop_active );
						if ( settings::g_movement.m_helper.enabled.value )
						{
							const float norm = bhop_standable_normal.load( std::memory_order_relaxed );
							features::movement::helper::poll_scan( snap->networked_origin,
								norm > 0.1f ? norm : 0.7f, trace_player_bbox, pawn->object );
						}
					}
				}
			}
			if ( fastladder && expected )
			{
				const auto movement =
					memory::safe_read<std::uintptr_t>( pawn->object + movement_services ).value_or( 0 );
				apply_fastladder( movement, expected );
			}
			if ( strafe && expected && !pixelsurf_active && !edge_active && !edgebug_active )
			{
				apply_strafe( base, *entities, *pawn, *reinterpret_cast<native_command*>( expected ), *frame,
							  physical_buttons, strafe, jumpbug_release );
			}
			if ( settings::g_movement.fast_stop.value && expected && *type == 2 && !jumpbug_active && !bhop_active &&
				 ( memory::safe_read<std::uint32_t>( pawn->object + flags ).value_or( 0 ) & 1u ) &&
				 !( physical_buttons & ( 2ull | 8ull | 16ull | 512ull | 1024ull ) ) )
			{
				const auto movement = memory::safe_read<std::uintptr_t>( pawn->object + movement_services ).value_or( 0 );
				const auto pre = movement ? systems::prediction::capture_prestate( pawn->object, movement ) : std::nullopt;
				if ( pre )
				{
					const float hspeed = std::hypot( pre->networked_velocity.x, pre->networked_velocity.y );
					if ( hspeed > 18.0f && hspeed < 600.0f )
					{
						auto& cmd = *reinterpret_cast<native_command*>( expected );
						if ( cmd.message.m_base )
						{
							auto& cmd_base = *proto::impl_ptr<proto::base_usercmd_pb>( cmd.message.m_base );
							const float view_yaw = frame->angles.y * ( std::numbers::pi_v<float> / 180.0f );
							const float vel_yaw = std::atan2( pre->networked_velocity.y, pre->networked_velocity.x );
							const float rel = vel_yaw - view_yaw;
							// Opposite direction in CS2 (+leftmove = left = +90 deg, so braking is -sin(rel))
							const float brake = std::clamp( hspeed / 70.0f, 0.25f, 1.0f );
							cmd_base.set_forwardmove( -std::cos( rel ) * brake );
							cmd_base.set_leftmove( -std::sin( rel ) * brake );
							auto outgoing = *frame;
							outgoing.forward = cmd_base.forwardmove( );
							outgoing.left = cmd_base.leftmove( );
							outgoing.protobuf_buttons = cmd.buttons.value;
							outgoing.protobuf_changed = cmd.buttons.changed;
							outgoing.protobuf_scroll = cmd.buttons.scroll;
							( void )assign_command_crc( cmd_base, outgoing, native_functions( base ) );
							reinterpret_cast<std::size_t ( * )( std::uintptr_t )>( command_binding.command_size )(
								expected + proto::message_impl_offset );
						}
					}
				}
			}
			if ( settings::g_movement.fireman.value && expected && *type == 9 &&
				 !( memory::safe_read<std::uint32_t>( pawn->object + flags ).value_or( 0 ) & 1u ) &&
				 !( physical_buttons & ( 1ull | 2048ull ) ) )
			{
				const auto movement = memory::safe_read<std::uintptr_t>( pawn->object + movement_services ).value_or( 0 );
				const auto pre = movement ? systems::prediction::capture_prestate( pawn->object, movement ) : std::nullopt;
				if ( pre && pre->networked_velocity.z <= -35.0f )
				{
					auto& cmd = *reinterpret_cast<native_command*>( expected );
					if ( cmd.message.m_base )
					{
						auto& cmd_base = *proto::impl_ptr<proto::base_usercmd_pb>( cmd.message.m_base );
						if ( auto* btn = command_button_message( cmd_base, native_layout( base ), native_functions( base ) ) )
						{
							std::array<proto::subtick_move_step, 1> jstep{ };
							jstep[ 0 ].set_button( 2ull );
							jstep[ 0 ].set_pressed( true );
							jstep[ 0 ].set_when( 0.001f );
							( void )replace_command_steps( cmd_base, native_layout( base ), native_functions( base ), 2ull, 0,
														   std::span{ jstep.data( ), 1 } );
							cmd.buttons.value |= 2ull;
							cmd.buttons.changed |= 2ull;
							btn->set_buttonstate1( cmd.buttons.value );
							btn->set_buttonstate2( cmd.buttons.changed );
							cmd_base.m_has_bits.bits[ 0 ] |= 2;
							auto outgoing = *frame;
							outgoing.forward = cmd_base.forwardmove( );
							outgoing.left = cmd_base.leftmove( );
							outgoing.protobuf_buttons = cmd.buttons.value;
							outgoing.protobuf_changed = cmd.buttons.changed;
							outgoing.protobuf_scroll = cmd.buttons.scroll;
							( void )assign_command_crc( cmd_base, outgoing, native_functions( base ) );
							reinterpret_cast<std::size_t ( * )( std::uintptr_t )>( command_binding.command_size )(
								expected + proto::message_impl_offset );
						}
					}
				}
			}
			if ( settings::g_movement.slidewalk.value && expected && *type == 2 &&
				 ( memory::safe_read<std::uint32_t>( pawn->object + flags ).value_or( 0 ) & 1u ) )
			{
				auto& cmd = *reinterpret_cast<native_command*>( expected );
				if ( cmd.message.m_base )
				{
					auto& cmd_base = *proto::impl_ptr<proto::base_usercmd_pb>( cmd.message.m_base );
					if ( auto* btn = command_button_message( cmd_base, native_layout( base ), native_functions( base ) ) )
					{
						constexpr std::uint64_t k_move_mask = 8ull | 16ull | 512ull | 1024ull;
						std::uint64_t v = cmd.buttons.value & ~k_move_mask;
						if ( cmd_base.m_forwardmove > 0.05f ) v |= 16ull;
						else if ( cmd_base.m_forwardmove < -0.05f ) v |= 8ull;
						if ( cmd_base.m_leftmove > 0.05f ) v |= 1024ull;
						else if ( cmd_base.m_leftmove < -0.05f ) v |= 512ull;
						cmd.buttons.value = v;
						btn->set_buttonstate1( v );
						cmd_base.m_has_bits.bits[ 0 ] |= 2;
						auto outgoing = *frame;
						outgoing.forward = cmd_base.forwardmove( );
						outgoing.left = cmd_base.leftmove( );
						outgoing.protobuf_buttons = cmd.buttons.value;
						outgoing.protobuf_changed = cmd.buttons.changed;
						outgoing.protobuf_scroll = cmd.buttons.scroll;
						( void )assign_command_crc( cmd_base, outgoing, native_functions( base ) );
						reinterpret_cast<std::size_t ( * )( std::uintptr_t )>( command_binding.command_size )(
							expected + proto::message_impl_offset );
					}
				}
			}
		}
		constexpr auto throw_movement = cstypes::command_buttons::in_forward | cstypes::command_buttons::in_back |
			cstypes::command_buttons::in_moveleft | cstypes::command_buttons::in_moveright | cstypes::command_buttons::in_sprint;
		constexpr auto throw_interrupt = cstypes::command_buttons::in_jump | cstypes::command_buttons::in_duck |
			cstypes::command_buttons::in_use;
		struct throw_preview_sample {
			std::chrono::steady_clock::time_point captured{};
			std::uint64_t local{}, directions{};
			std::uint32_t weapon{};
			float yaw{};
			math::vector3 velocity{};
		};
		atomic_snapshot<throw_preview_sample> throw_preview;
		std::atomic_flag writing_throw_preview;

		std::optional<throw_preview_sample> apply_straight_throw( std::uintptr_t input, std::uintptr_t address )
		{
			namespace straight_throw = features::misc::straight_throw;
			static thread_local straight_throw::ground_velocity samples;
			if ( !requested_straight_throw.load( std::memory_order_acquire ) || !address ||
				 !movement_schema_ready.load( std::memory_order_acquire ) || !grenade_action.valid( ) )
			{
				samples.reset( );
				return {};
			}
			const auto local = latest_local_player( );
			const auto entities = runtime_entities( );
			const auto* player = current_player_bindings( );
			if ( !local || !local->alive( ) || local->in_freezetime || local->in_cinematic || !entities || !player ||
				 memory::safe_read<std::uintptr_t>( input ) != command_binding.input.layout.vtable )
			{
				samples.reset( );
				return {};
			}
			const auto pawn = entities->by_handle( local->pawn_handle );
			const auto controller = entities->by_handle( local->controller_handle );
			if ( !pawn || !controller || memory::safe_read<std::uintptr_t>( pawn->object ) != player->pawn_vtable ||
				 memory::safe_read<std::uintptr_t>( controller->object ) != player->controller_vtable ||
				 memory::safe_read<std::uint32_t>( controller->object + player->pawn_handle ) != pawn->handle )
			{
				samples.reset( );
				return {};
			}
			const auto services = memory::safe_read<std::uintptr_t>( pawn->object + weapon_services ).value_or( 0 );
			const auto handle = services ? memory::safe_read<std::uint32_t>( services + active_weapon ) : std::nullopt;
			const auto weapon = handle ? entities->by_handle( *handle ) : std::nullopt;
			const auto data = weapon ? memory::safe_read<std::uintptr_t>( weapon->object + weapon_data ).value_or( 0 ) : 0;
			if ( !data || memory::safe_read<std::uint32_t>( data + weapon_type ) != cstypes::weapon_type::grenade )
			{
				samples.reset( );
				return {};
			}
			const auto throw_time = memory::safe_read<float>( weapon->object + grenade_throw );
			const bool throwing = throw_time && std::isfinite( *throw_time ) && *throw_time > 0.f;
			const auto frame = read_current_command( command_binding.manager_storage, entities->handle_index( controller->handle ),
													command_binding.layout, nullptr, address );
			const auto grounded = memory::safe_read<std::uint32_t>( pawn->object + flags );
			const auto mode = memory::safe_read<std::uint8_t>( pawn->object + move_type );
			const auto current = memory::safe_read<math::vector3>( pawn->object + runtime_velocity );
			const auto view = read_input_angles_object( input, command_binding.input.layout );
			using namespace cstypes::command_buttons;
			constexpr std::uint64_t attacks = in_attack | in_second_attack;
			// Ownership comes from the validated controller and its command ring.
			// The protobuf pawn handle uses a different encoding than entity handles.
			if ( !frame || !grounded || !( *grounded & 1u ) || mode != cstypes::move_type::walk || !current || !view ||
				 ( ( frame->buttons | frame->changed ) & throw_interrupt ) || frame->jump_edge )
			{
				samples.reset( );
				return {};
			}
			const auto pin = memory::safe_read<std::uint8_t>( weapon->object + grenade_pin );
			const auto held = memory::safe_read<std::uint64_t>( input + command_binding.held_buttons );
			if ( !pin || *pin > 1 || !held ) return {};
			const bool releasing = throwing || ( *pin && !( frame->buttons & attacks ) && ( frame->changed & attacks ) );
			const auto directions = *held & throw_movement;
			const auto predicted = samples.sample( local->identity( ), weapon->handle, frame->sequence, *current,
												   directions, view->y, releasing );
			if ( !predicted || memory::safe_read<std::uint32_t>( weapon->object + grenade_action.owner ) != pawn->handle )
				return {};

			auto& command = *reinterpret_cast<native_command*>( address );
			auto* base = proto::impl_ptr<proto::base_usercmd_pb>( command.message.m_base );
			if ( !base || base->m_impulse || frame->history < 1 || frame->history > 64 || frame->subticks > 64 ) return {};
			for ( int i = 0; i < frame->history; ++i )
			{
				const auto element = memory::safe_read<std::uintptr_t>(
					reinterpret_cast<std::uintptr_t>( command.message.m_input_history.m_rep ) + 8 + i * 8 );
				if ( !element || memory::safe_read<std::uintptr_t>( *element ) != command_binding.layout.history_vtable ) return {};
				const auto entry = memory::safe_read<proto::input_history_entry>( *element + proto::message_impl_offset );
				if ( !entry || memory::safe_read<std::uintptr_t>( reinterpret_cast<std::uintptr_t>( entry->m_view_angles ) )
								   != command_binding.layout.angles_vtable ) return {};
			}
			const throw_preview_sample preview{ std::chrono::steady_clock::now( ), local->identity( ), directions,
											   weapon->handle, view->y, *predicted };
			if ( !releasing ) return preview;

			const auto strength = memory::safe_read<float>( weapon->object + grenade_action.strength );
			const auto speed = memory::safe_read<float>( data + grenade_action.speed );
			if ( !strength || *strength < 0.f || *strength > 1.f || !speed || *speed > 10000.f ) return {};
			const auto corrected = straight_throw::corrected_angles( *view, *predicted, *strength, *speed );
			if ( !corrected ) return {};

			// Reuse the reversible angle and movement edit. Keep native button
			// edges intact: the engine owns grenade release and timing.
			features::combat::antiaim_transaction edit;
			if ( !edit.apply( command, frame->angles, *corrected, false, throw_interrupt ) ) return {};
			auto outgoing = *frame;
			outgoing.angles = *corrected;
			outgoing.forward = base->forwardmove( );
			outgoing.left = base->leftmove( );
			if ( !assign_command_crc( *base, outgoing, command_binding.protobuf.functions ) ) return {};
			edit.commit( );
			preserve_input_angles = true;
			return preview;
		}

		void process_command( std::uintptr_t input, int slot, bool active, std::uintptr_t expected = 0 )
		{
			process_movement_command( input, slot, active, expected );
			process_runtime_command( input, slot, expected );
			if ( slot == 0 )
			{
				static thread_local bool published{};
				const auto preview = apply_straight_throw( input, expected );
				if ( ( preview || published ) && !writing_throw_preview.test_and_set( std::memory_order_acquire ) )
				{
					throw_preview.publish( preview.value_or( throw_preview_sample{} ) );
					writing_throw_preview.clear( std::memory_order_release );
					published = preview.has_value( );
				}
			}
		}

		void apply_fastladder( std::uintptr_t movement, std::uintptr_t command )
		{
			if ( !requested_fastladder.load( std::memory_order_relaxed ) )
			{
				return;
			}
			if (!movement_schema_ready.load(std::memory_order_acquire)) return;
			const auto client = command_binding.base;
			const auto identity = memory::safe_read<native_command>( command );
			if ( !client || !identity || identity->number < 0 ||
				 identity->vtable != command_binding.layout.command_vtable ||
				 identity->proto_vtable != command_binding.layout.command_proto_vtable ||
				 identity->buttons.vtable != command_binding.layout.buttons_vtable ||
				 !identity->message.m_base ||
				 memory::safe_read<std::uintptr_t>( reinterpret_cast<std::uintptr_t>( identity->message.m_base ) ) !=
					 command_binding.layout.base_vtable )
			{
				return;
			}
			const auto kind = memory::safe_read<int>( command + command_binding.layout.ring.kind );
			if ( kind != 1 && kind != 2 )
			{
				return;
			}
			const auto key = context.load( std::memory_order_acquire );
			const auto entities = runtime_entities( );
			const auto pawn = entities ? entities->by_handle( std::uint32_t( key ) ) : std::nullopt;
			if ( !pawn || memory::safe_read<std::uintptr_t>( pawn->object + movement_services ) != movement ||
				 memory::safe_read<std::uintptr_t>( movement ) != command_binding.movement_vtable ||
				 memory::safe_read<int>( pawn->object + runtime_health ).value_or( 0 ) <= 0 ||
				 memory::safe_read<std::uint8_t>( pawn->object + runtime_life ) != 0 ||
				 memory::safe_read<std::uint8_t>( pawn->object + move_type ) != 9 )
			{
				return;
			}
			auto& cmd = *reinterpret_cast<native_command*>( command );
			auto& base = *proto::impl_ptr<proto::base_usercmd_pb>( cmd.message.m_base );
			auto& cached = ladder_commands[ std::size_t( identity->number ) % ladder_commands.size( ) ];
			if ( cached.pawn != pawn->object || cached.handle != pawn->handle || cached.sequence != identity->number )
			{
				cached = { pawn->object, pawn->handle, identity->number };
			}
			if ( !cached.captured )
			{
				for ( const auto value : { base.m_forwardmove, base.m_leftmove, base.m_upmove } )
				{
					if ( !std::isfinite( value ) || std::abs( value ) > 450 )
					{
						return;
					}
				}
				cached.movement = { base.m_forwardmove, base.m_leftmove, base.m_upmove };
				cached.captured = true;
			}
			const auto input =
				memory::safe_read<std::uintptr_t>( command_binding.input.storage ).value_or( 0 );
			command_frame seed{ };
			seed.sequence = identity->number;
			seed.forward = cached.movement.x;
			seed.left = cached.movement.y;
			seed.up = cached.movement.z;
			const auto physical = systems::input::capture_movement_frame(
				input, seed,
				command_binding.input.layout );
			if ( !physical || ( physical->forward == 0 && physical->left == 0 ) )
			{
				return;
			}
			const auto layout = native_layout( client );
			const auto functions = native_functions( client );
			auto outgoing = *physical;
			if ( !features::movement::fastladder::on_create_move( cmd, layout, functions, outgoing ) )
			{
				return;
			}
			preserve_input_angles = true;
			( void )assign_command_crc( base, outgoing, functions );
			reinterpret_cast<std::size_t ( * )( std::uintptr_t )>( command_binding.command_size )(
				command + proto::message_impl_offset );
		}
		void setup_move( std::uintptr_t movement, std::uintptr_t command, std::uintptr_t data )
		{

			const auto next = original_setup.load( std::memory_order_acquire );
			if ( !next )
			{
				return;
			}
									const auto traced = memory::safe_read<native_command>( command );
			const bool trace_prediction = traced && ( traced->buttons.value &
				(cstypes::command_buttons::in_attack | cstypes::command_buttons::in_second_attack) );
			const auto previous_spread_prediction = enter_spread_prediction( trace_prediction ? traced->number : -1 );
			next( movement, command, data );
			leave_spread_prediction( previous_spread_prediction );

		}

		void finalize_command( std::uintptr_t input, int slot, std::uintptr_t command )
		{
			const auto next = original_finalize.load( std::memory_order_acquire );
			if ( !next )
			{
				return;
			}

			next( input, slot, command );

			// The original finalize populates input history needed by combat.
			process_command( input, slot, true, command );

		}
		void restore_input( std::uintptr_t input, int slot )
		{
			const auto next = original_restore.load( std::memory_order_acquire );
			if ( !next )
			{
				return;
			}
			const bool requested = slot == 0 && preserve_input_angles;
			const auto local = slot == 0 ? latest_local_player( ) : std::nullopt;
			if ( slot == 0 && silent_hold && ( !local || !local->alive( ) || local->identity( ) != silent_owner ||
				 std::chrono::steady_clock::now( ) - silent_started > std::chrono::milliseconds( 200 ) ) )
			{
				silent_hold = false;
				saved_input_angles.reset( );
				velocity::debug::log( "[commands] discarded stale silent camera state" );
			}
			const bool bound = requested && command_bound.load( std::memory_order_acquire ) &&
				input && memory::safe_read<std::uintptr_t>( input ) == command_binding.input.layout.vtable;
			const auto fallback_addr = bound ? input + command_binding.input.layout.fallback : 0;
			auto fallback_before = fallback_addr ? memory::safe_read<math::vector3>( fallback_addr ) : std::nullopt;
			if ( fallback_before && ( !std::isfinite( fallback_before->x ) || !std::isfinite( fallback_before->y ) ||
				 !std::isfinite( fallback_before->z ) || fallback_before->length_sqr( ) > 1e12f ) )
			{
				fallback_before.reset( );
			}
			if ( bound && silent_hold && saved_input_angles )
			{
				fallback_before = *saved_input_angles;
			}
			if ( fallback_before )
			{
				fallback_before->z = 0.f;
			}
			if ( slot == 0 ) preserve_input_angles = false;
			next( input, slot );
			if ( requested && silent_hold ) { silent_hold = false; saved_input_angles.reset( ); }
			// Native RestoreInput (0x18db770) copies cmd->m_base->m_viewangles only
			// into CCSGOInput::fallback (+0x688) and never edits active records.
			// Restore fallback directly when it was overwritten by a silent angle so
			// live mouse records stay untouched and camera.cpp never reads a silent pose.
			if ( fallback_before && fallback_addr )
			{
				const auto fallback_after = memory::safe_read<math::vector3>( fallback_addr );
				if ( fallback_after &&
					( std::abs( fallback_after->x - fallback_before->x ) > .0001f ||
					  std::abs( fallback_after->y - fallback_before->y ) > .0001f ||
					  std::abs( fallback_after->z - fallback_before->z ) > .0001f ) )
				{
					static auto next_restore_log = std::chrono::steady_clock::time_point{ };
					const auto now = std::chrono::steady_clock::now( );
					if ( now >= next_restore_log )
					{
						next_restore_log = now + std::chrono::milliseconds( 500 );
						const auto count_now = memory::safe_read<int>( input + command_binding.input.layout.count ).value_or( -1 );
						velocity::debug::log( "[commands] restore_input_fallback count=%d before=(%.2f,%.2f,%.2f) after=(%.2f,%.2f,%.2f)",
							count_now, fallback_before->x, fallback_before->y, fallback_before->z,
							fallback_after->x, fallback_after->y, fallback_after->z );
					}
					( void )memory::safe_write( fallback_addr, *fallback_before );
				}
			}
		}

		void create_move( std::uintptr_t input, int slot, bool active )
		{
			const auto next = original.load( std::memory_order_acquire );
			if ( !next )
			{
				return;
			}

			if ( slot == 0 )
			{
				poll_events( );
			}
			if ( slot == 0 && silent_hold &&
				 (!settings::g_combat.m_ragebot.enabled.value || features::combat::legit_enabled()) )
			{
				silent_hold = false;
				saved_input_angles.reset( );
			}
			next( input, slot, active );
			// Consume the command after the engine has populated its protobuf and
			// history sample. This is the point that produced server-registered
			// shots while preserving the fallback camera angle.
			if ( slot == 0 && command_bound.load( std::memory_order_acquire ) )
			{
				process_runtime_command( input, slot, 0 );

			}
		}

	} // namespace

	bool scoreboard_input_held( )
	{
		if ( !command_bound.load(std::memory_order_acquire) || !command_binding.held_buttons ) return false;
		const auto input = memory::safe_read<std::uintptr_t>(command_binding.input.storage).value_or(0);
		if ( !input || memory::safe_read<std::uintptr_t>(input) != command_binding.input.layout.vtable ) return false;
		const auto buttons = memory::safe_read<std::uint64_t>(input + command_binding.held_buttons).value_or(0);
		return (buttons & cstypes::command_buttons::in_showscores) != 0;
	}

	std::optional<math::vector3> straight_throw_preview_velocity(
		std::uint64_t local, std::uint32_t weapon, std::uintptr_t pawn, float yaw, const math::vector3& velocity )
	{
		if ( !requested_straight_throw.load( std::memory_order_acquire ) ) return {};
		const auto sample = throw_preview.read( );
		const auto now = std::chrono::steady_clock::now( );
		if ( !sample || sample->local != local || sample->weapon != weapon || sample->captured > now ||
			 now - sample->captured > std::chrono::milliseconds( 50 ) ||
			 std::abs( std::remainder( yaw - sample->yaw, 360.f ) ) >= 1.f ||
			 ( velocity - sample->velocity ).length_sqr( ) > 16.f )
			return {};
		const auto input = memory::safe_read<std::uintptr_t>( command_binding.input.storage ).value_or( 0 );
		if ( !input || memory::safe_read<std::uintptr_t>( input ) != command_binding.input.layout.vtable ) return {};
		const auto held = memory::safe_read<std::uint64_t>( input + command_binding.held_buttons );
		const auto pawn_flags = memory::safe_read<std::uint32_t>( pawn + flags );
		if ( !held || ( *held & throw_interrupt ) || ( *held & throw_movement ) != sample->directions ||
			 !pawn_flags || !( *pawn_flags & 1u ) ||
			 memory::safe_read<std::uint8_t>( pawn + move_type ) != cstypes::move_type::walk )
			return {};
		return sample->velocity;
	}

	bool prepare_command_history( native_command& command )
	{
		if ( !command_bound.load( std::memory_order_acquire ) ) return false;
		const auto count = command.message.input_history_size( );
		if ( count < 1 || count > 4096 || !repeated_valid( command.message.m_input_history ) ) return false;
		const auto& binding = command_binding.protobuf;
		std::vector<void*> angle_owners;
		angle_owners.reserve(std::size_t(count)+1);
		if ( const auto* base=proto::impl_ptr<proto::base_usercmd_pb>(command.message.m_base); base && base->m_viewangles )
			angle_owners.push_back(base->m_viewangles);
		for ( int i = 0; i < count; ++i )
		{
			auto* entry = command.message.mutable_input_history( i );
			if ( !entry ) return false;
			const auto raw = reinterpret_cast<std::uintptr_t>( entry ) - proto::message_impl_offset;
			if ( memory::safe_read<std::uintptr_t>( raw ) != command_binding.layout.history_vtable ) return false;
			const auto arena = command_arena( raw );
			if ( !arena ) return false;
			const auto ensure = [ & ]( auto*& pointer, auto allocate, std::uintptr_t table ) {
				if ( pointer ) return memory::safe_read<std::uintptr_t>( reinterpret_cast<std::uintptr_t>( pointer ) ) == table;
				const auto object = allocate( *arena );
				if ( !object || memory::safe_read<std::uintptr_t>( object ) != table ) return false;
				pointer = reinterpret_cast<std::remove_reference_t<decltype( pointer )>>( object ); return true;
			};
			if ( !ensure( entry->m_view_angles, binding.allocate_angles, command_binding.layout.angles_vtable ) || !ensure( entry->m_cl_interp, binding.allocate_cl_interp, binding.cl_interp_vtable ) || !ensure( entry->m_sv_interp0, binding.allocate_interp, binding.interp_vtable ) || !ensure( entry->m_target_head_pos_check, binding.allocate_vector, binding.vector_vtable ) || !ensure( entry->m_target_abs_pos_check, binding.allocate_vector, binding.vector_vtable ) || !ensure( entry->m_target_abs_ang_check, binding.allocate_angles, command_binding.layout.angles_vtable ) ) return false;
			if ( std::find(angle_owners.begin(),angle_owners.end(),entry->m_view_angles)!=angle_owners.end() ) {
				// Different base/history poses require independently owned protobuf angle messages.
				const auto source=memory::safe_read<proto::msg_qangle>(reinterpret_cast<std::uintptr_t>(entry->m_view_angles)+proto::message_impl_offset);
				if ( !source || !binding.allocate_angles ) return false;
				const auto clone=binding.allocate_angles(*arena);
				if ( !clone || memory::safe_read<std::uintptr_t>(clone)!=command_binding.layout.angles_vtable ) return false;
				*reinterpret_cast<proto::msg_qangle*>(clone+proto::message_impl_offset)=*source;
				entry->m_view_angles=reinterpret_cast<proto::msg_qangle*>(clone);
			}
			angle_owners.push_back(entry->m_view_angles);
		}
		return true;
	}

	void poll_command_bindings( )
	{
		if ( command_bound.load( std::memory_order_acquire ) ) return;
		static std::uintptr_t rejected_base{};
		static std::string rejected_build;
		const auto module = memory::find_module( "libclient.so" );
		if ( !module || ( module->base == rejected_base && module->build_id == rejected_build ) ) return;
		auto* held = dlopen( module->path.c_str( ), RTLD_NOW | RTLD_NOLOAD );
		if ( !held ) return;
		auto retained = memory::find_module( module->path );
		if ( !retained || retained->base != module->base || retained->build_id != module->build_id ) { dlclose( held ); return; }
		std::optional<command_bindings> discovered;
		try { discovered = discover_command_bindings( *retained ); }
		catch ( ... ) { dlclose( held ); throw; }
		if ( !discovered )
		{
			rejected_base = retained->base;
			rejected_build = retained->build_id;
			dlclose( held );
			return;
		}
		command_binding = *discovered;
		command_module = std::move( retained );

		// Pin the successful module reference for native callbacks and wire readers.
		command_bound.store( true, std::memory_order_release );
		std::fprintf( stderr, "[velocity] native command runtime bindings: count=%u stride=%x sequence=%x kind=%x secondary=%zx slots=%u/%u/%u/%u\n", command_binding.layout.ring.count, command_binding.layout.ring.stride, command_binding.layout.ring.sequence, command_binding.layout.ring.kind, command_binding.layout.command_proto_vtable - command_binding.base, command_binding.create_slot, command_binding.restore_slot, command_binding.finalize_slot, command_binding.setup_slot );
	}

	void update_command_input( const movement_input& requested )
	{
		features::combat::publish_legit_settings();
		features::combat::g_rage.publish_force_shot_binds( );
		const auto& trajectory = settings::g_misc.m_projectile_trajectory;
		requested_straight_throw.store( trajectory.enabled.value && trajectory.straight_throw.value,
									  std::memory_order_release );
		requested_speed.store( std::isfinite( requested.slowwalk_speed ) && requested.slowwalk_speed > 0
								   ? std::clamp( requested.slowwalk_speed, 1.f, 100.f )
								   : 0.f,
							   std::memory_order_release );
		requested_fastladder.store( requested.fastladder, std::memory_order_release );
		requested_edgejump.store( requested.edgejump, std::memory_order_release );
		requested_edgestop.store( requested.edgestop, std::memory_order_release );
		requested_jumpbug.store( requested.jumpbug,
								 std::memory_order_release );
		requested_bhop.store( requested.bunnyhop, std::memory_order_release );
		requested_edgebug.store( requested.edgebug ? 1u | unsigned( std::clamp( requested.edgebug_mode, 0, 4 ) ) << 1 |
														 unsigned( std::clamp( requested.edgebug_passes, 1, 5 ) ) << 4 |
														 ( requested.edgebug_jump_steps ? 0x80u : 0u )
												   : 0u,
								 std::memory_order_release );
		requested_strafe.store( ( requested.airstrafe ? 1u : 0u ) | ( requested.fully_directional ? 4u : 0u ),
								std::memory_order_release );
		publish_strafe_physics( );
		publish_bhop_physics( );
		publish_movement_physics( );
		const auto local = latest_local_player( );
		context.store( local ? local->identity( ) : 0, std::memory_order_release );
		if ( command_bound.load(std::memory_order_acquire) && !movement_schema_ready.load(std::memory_order_acquire) ) poll_movement_schema();
		static auto* hook = new hooking::dispatch;
		if ( hook->active( ) )
		{
			return;
		}
		static auto retry = std::chrono::steady_clock::time_point{ };
		const auto now = std::chrono::steady_clock::now( );
		if ( now < retry )
		{
			return;
		}
		retry = now + std::chrono::seconds( 1 );
		if ( !command_bound.load( std::memory_order_acquire ) || !command_module ) return;
		poll_movement_schema();
		const auto base = command_binding.base;
		const auto& module = command_module;
		const auto input = memory::safe_read<std::uintptr_t>( command_binding.input.storage );
		if ( !input || !*input ||
			 memory::safe_read<std::uintptr_t>( *input ) != command_binding.input.layout.vtable )
		{
			return;
		}
		static auto* restore_hook = new hooking::dispatch;
		const auto restore_target = command_binding.restore;
		original_restore.store( reinterpret_cast<restore_input_fn>( restore_target ), std::memory_order_release );
		if ( !restore_hook->active( ) &&
			 !restore_hook->install_readonly(
				 *module, command_binding.input.layout.vtable - base + command_binding.restore_slot * 8, restore_target,
				 reinterpret_cast<std::uintptr_t>( &restore_input ) ) )
		{
			return;
		}
		static auto* finalize_hook = new hooking::dispatch;
		const auto finalizer = command_binding.finalize;
		original_finalize.store( reinterpret_cast<finalize_command_fn>( finalizer ), std::memory_order_release );
		if ( !finalize_hook->active( ) &&
			 finalize_hook->install_readonly(
				 *module, command_binding.input.layout.vtable - base + command_binding.finalize_slot * 8, finalizer,
				 reinterpret_cast<std::uintptr_t>( &finalize_command ) ) )
		{
			std::fprintf( stderr, "[velocity] native command finalizer attached before controller simulation\n" );
		}

		if ( !finalize_hook->active( ) )
		{
			return;
		}
		static auto* setup_hook = new hooking::dispatch;
		const auto setup_target = command_binding.setup;
		original_setup.store( reinterpret_cast<setup_move_fn>( setup_target ), std::memory_order_release );
		if ( !setup_hook->active( ) &&
			 setup_hook->install_readonly(
				 *module, command_binding.movement_vtable - base + command_binding.setup_slot * 8, setup_target,
				 reinterpret_cast<std::uintptr_t>( &setup_move ) ) )
		{
			std::fprintf( stderr, "[velocity] native SetupMove observer attached through runtime slot %u\n", command_binding.setup_slot );

		}

		if ( hook->active( ) )
		{
			return;
		}
		const auto target = command_binding.create_move;
		original.store( reinterpret_cast<create_move_fn>( target ), std::memory_order_release );
		if ( hook->install_readonly( *module,
									 command_binding.input.layout.vtable - base + command_binding.create_slot * 8,
									 target, reinterpret_cast<std::uintptr_t>( &create_move ) ) )
		{
			std::fprintf( stderr, "[velocity] native CreateMove attached through runtime CCSGOInput slot %u\n", command_binding.create_slot );
		}
		else if ( hook->active( ) )
		{
			( void )hook->reset( );
		}
	}
} // namespace velocity::game
