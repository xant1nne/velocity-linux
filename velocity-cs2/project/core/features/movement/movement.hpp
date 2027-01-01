#pragma once
#include <core/systems/prediction.hpp>
#include <core/features/movement/stamina.hpp>
#include <core/systems/tracing.hpp>
#include <core/systems/command_mutation.hpp>

namespace features::movement {
	struct movement_contact {
		float fraction{ };
		math::vector3 normal{ }, velocity{ };
		bool sliding_uphill{ }, ground_probe{ };
	};
	struct contact_path {
		math::vector3 origin{ }, velocity{ }, mins{ }, maxs{ };
		float gravity{ }, standable_normal{ .7f };
	};
	using contact_trace = std::optional<velocity::game::trace_result> ( * )( const math::vector3&, const math::vector3&,
																			 const math::vector3&, const math::vector3&,
																			 std::uintptr_t );
	[[nodiscard]] std::optional<movement_contact> predict_contact( const contact_path& path, contact_trace query,
																   std::uintptr_t context );
	struct bhop_physics {
		float gravity{ }, standable_normal{ }, spam_penalty{ };
		bool auto_bunnyhopping{ };
	};
	struct strafe_context {
		systems::prediction::state pre{ };
		math::vector3 physical_angles{ }, command_angles{ };
		float duck_amount{ };
		float forward{ }, left{ }, max_speed{ }, air_acceleration{ }, air_max_wishspeed{ }, gravity{ },
			stamina_recovery{ };
		std::uint64_t buttons{ };
		bool airstrafe_enabled{ }, fully_directional{ };
		bool quantized{ }, subtick_angles{ }, auto_bunnyhopping{ }, unlimited_bunnyhopping{ },
			accelerate_use_weapon_speed{ true };
		bool camera_action{ }, firing{ }, assist_active{ }, wants_stop{ }, grenade{ }, throwing{ }, fixed_antiaim{ };
		std::optional<movement_contact> contact;
	};
	struct strafe_plan {
		math::vector3 angles{ };
		float forward{ }, left{ }, fixed_yaw_delta{ };
		math::vector3 end_velocity{ }, end_impulse{ };
		std::array<proto::subtick_move_step, 32> steps{ };
		std::size_t size{ };
		bool handled{ }, has_end_velocity{ };
		[[nodiscard]] proto::subtick_move_step* acquire( )
		{
			return size < steps.size( ) ? &steps[ size++ ] : nullptr;
		}
	};
	[[nodiscard]] bool apply_strafe_plan( velocity::game::native_command& command,
										  const velocity::game::command_layout& layout,
										  const velocity::game::command_functions& functions, const strafe_plan& plan );
	[[nodiscard]] bool valid_strafe_context( const strafe_context& ctx );
	class airstrafe {
	public:
		[[nodiscard]] std::optional<strafe_plan> on_create_move( const strafe_context& ctx );

	private:
		void analog_path( strafe_plan& plan, const strafe_context& ctx );
		void quantized_path( strafe_plan& plan, const strafe_context& ctx );
		void check_button( std::uintptr_t current_buttons, std::uintptr_t button );
		[[nodiscard]] static math::vector2 movement_from_buttons( std::uintptr_t buttons );
		std::uintptr_t m_last_buttons{ }, m_last_pressed{ };
		unsigned m_substep_counter{ };
		float m_smoothed_yaw{ };
		bool m_has_smoothed_yaw{ };
	};

	class fastladder {
	public:
		[[nodiscard]] static bool on_create_move( velocity::game::native_command& command,
												  const velocity::game::command_layout& layout,
												  const velocity::game::command_functions& functions,
												  velocity::game::command_frame& frame );
	};

	class edgejump {
	public:
		[[nodiscard]] static bool on_create_move( velocity::game::native_command& command, const velocity::game::command_layout& layout, const velocity::game::command_functions& functions, const contact_path& path, contact_trace query, std::uintptr_t context );
	};

	struct stop_physics {
		float friction{ }, stop_speed{ }, acceleration{ }, surface_friction{ }, weapon_speed{ };
	};
	class edgestop {
	public:
		[[nodiscard]] static bool on_create_move( velocity::game::native_command& command, const velocity::game::command_layout& layout, const velocity::game::command_functions& functions, const contact_path& path, const stop_physics& physics, const math::vector2& input, float view_yaw, contact_trace query, std::uintptr_t context );
	};

	class edgebug {
	public:
		[[nodiscard]] static bool holds_lock( ) noexcept;
		[[nodiscard]] static bool on_create_move( velocity::game::native_command& command, const velocity::game::command_layout& layout, const velocity::game::command_functions& functions, const contact_path& path, int mode, int passes, bool include_jump, std::uint64_t physical_buttons, contact_trace query, std::uintptr_t context, const math::vector3& setup_base = { }, const math::vector3& validate_base = { } );
	};

	class pixel_surf {
	public:
		[[nodiscard]] static bool is_surfing( ) noexcept;
		[[nodiscard]] static bool on_create_move( velocity::game::native_command& command, const velocity::game::command_layout& layout, const velocity::game::command_functions& functions, const contact_path& path, std::uint64_t physical_buttons, contact_trace query, std::uintptr_t context, const math::vector3& setup_base = { }, const math::vector3& validate_base = { } );
	};

	class texturebug {
	public:
		[[nodiscard]] static bool on_create_move( velocity::game::native_command& command, const velocity::game::command_layout& layout, const velocity::game::command_functions& functions, const contact_path& path, std::uint64_t physical_buttons, contact_trace query, std::uintptr_t context, const math::vector3& setup_base = { }, const math::vector3& validate_base = { } );
	};

	class risebug {
	public:
		[[nodiscard]] static bool on_create_move( velocity::game::native_command& command, const velocity::game::command_layout& layout, const velocity::game::command_functions& functions, const contact_path& path, std::uint64_t physical_buttons, contact_trace query, std::uintptr_t context, const math::vector3& setup_base = { }, const math::vector3& validate_base = { } );
	};

	class head_surf {
	public:
		[[nodiscard]] static bool on_create_move( velocity::game::native_command& command, const velocity::game::command_layout& layout, const velocity::game::command_functions& functions, const contact_path& path, std::uint64_t physical_buttons, contact_trace query, std::uintptr_t context, const math::vector3& setup_base = { }, const math::vector3& validate_base = { } );
	};

	class jumpbug {
	public:
		[[nodiscard]] static bool prepare_crouch( velocity::game::native_command& command, const velocity::game::command_layout& layout, const velocity::game::command_functions& functions, const contact_path& path, float jump_impulse, std::uint64_t physical_buttons, std::uint64_t previous_buttons, contact_trace query, std::uintptr_t context );
		[[nodiscard]] static bool on_create_move( velocity::game::native_command& command, const velocity::game::command_layout& layout, const velocity::game::command_functions& functions, const contact_path& path, float jump_impulse, std::uint64_t physical_buttons, contact_trace query, std::uintptr_t context, bool native_crouched = false );
	};

	struct bhop_schema {
		std::uint32_t movement_services{}, collision{}, mins{}, maxs{}, duck{}, gravity{};
	};
	class bhop {
	public:
		[[nodiscard]] static bool on_create_move( velocity::game::native_command& command,
												  const velocity::game::command_layout& layout,
												  const velocity::game::command_functions& functions,
												  const systems::prediction::state& prestate, std::uintptr_t pawn,
												  std::uintptr_t movement_services, std::uint64_t physical_buttons,
												  const bhop_physics& physics,
												  std::optional<bool> held_override = { }, const bhop_schema* schema = nullptr );
		[[nodiscard]] static std::optional<movement_contact> contact( std::uintptr_t pawn,
																	  std::uintptr_t movement_services,
																	  const systems::prediction::state& prestate,
																	  bool holding_duck, float gravity,
																	  float standable_normal, const bhop_schema* schema = nullptr );
	};
} // namespace features::movement
