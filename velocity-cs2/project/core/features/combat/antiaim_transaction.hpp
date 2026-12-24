
// ================================================================================
// Package distributed via @imguisource_bot
// Channel ImGui Source: @ImGui_Source_FIXNEY
// Channel shit src 🧨: @il2cpp_src
// ================================================================================

#pragma once
#include <core/features/combat/antiaim_logic.hpp>
#include <core/systems/commands.hpp>
#include <core/systems/command_mutation.hpp>
#include <utilities/cstypes.hpp>
#include <array>
#include <cmath>

namespace features::combat {
	// Keeps command, history and subticks reversible until CRC commit succeeds.
	class antiaim_transaction {
		static constexpr int capacity = 64;
		struct history_backup { proto::input_history_entry* entry{}; proto::input_history_entry old{}; proto::msg_qangle* angles{}; proto::msg_qangle old_angles{}; };
		struct step_backup { proto::subtick_move_step* step{}; proto::subtick_move_step old{}; };
		proto::base_usercmd_pb* base_{}; proto::base_usercmd_pb old_base_{};
		proto::msg_qangle* view_{}; proto::msg_qangle old_view_{};
		velocity::game::command_buttons* buttons_{}; velocity::game::command_buttons old_buttons_{};
		proto::in_button_state_pb* buttons_pb_{}; proto::in_button_state_pb old_buttons_pb_{};
		std::array<history_backup,capacity> histories_{}; std::array<step_backup,capacity> steps_{};
		int history_count_{}, step_count_{}, step_order_count_{}; bool applied_{};
		std::array<void*,capacity> old_step_order_{};
#if defined(VELOCITY_DEVELOPMENT)
		struct reject_info { const char* reason{"none"}; int a{}, b{}; std::uint64_t mask{}; float value{}; };
		reject_info last_reject_{};
		bool reject(const char* reason, int a = 0, int b = 0, std::uint64_t mask = 0, float value = 0.f) { last_reject_={reason,a,b,mask,value}; return false; }
#endif
	public:
#if defined(VELOCITY_DEVELOPMENT)
		const reject_info& last_reject() const { return last_reject_; }
#endif
		struct quantization {
			math::vector3 previous;
			const velocity::game::command_layout* layout;
			const velocity::game::command_functions* functions;
			std::optional<math::vector2> camera_movement{};
			std::optional<float> camera_yaw{};
		};
		antiaim_transaction() = default;
		antiaim_transaction(const antiaim_transaction&) = delete;
		antiaim_transaction& operator=(const antiaim_transaction&) = delete;
		~antiaim_transaction() { rollback(); }
		bool apply(velocity::game::native_command& command, const math::vector3& camera, const math::vector3& angles, bool on_ground = false, std::uint64_t actions = cstypes::command_buttons::in_attack | cstypes::command_buttons::in_second_attack | cstypes::command_buttons::in_use, const quantization* quant = nullptr, std::optional<std::uint64_t> previous_directions = std::nullopt) {
#if defined(VELOCITY_DEVELOPMENT)
#define VELOCITY_AA_REJECT(reason, ...) reject(reason, ##__VA_ARGS__)
			last_reject_={};
#else
#define VELOCITY_AA_REJECT(reason, ...) false
#endif
			if (applied_) return VELOCITY_AA_REJECT("already_applied");
			if (!std::isfinite(camera.y) || !std::isfinite(angles.x) || !std::isfinite(angles.y) || !std::isfinite(angles.z)) return VELOCITY_AA_REJECT("nonfinite_angles");
			if (command.buttons.value & actions) return VELOCITY_AA_REJECT("buttons_action", int(command.buttons.value & actions), 0, command.buttons.value);
			base_=proto::impl_ptr<proto::base_usercmd_pb>(command.message.m_base);
			if (!base_ || !base_->m_viewangles) return VELOCITY_AA_REJECT("no_base_or_view");
			if (base_->m_impulse) return VELOCITY_AA_REJECT("base_impulse", base_->m_impulse);
			const auto count=command.message.input_history_size(), steps=base_->subtick_moves_size();
			if (count < 0 || count > capacity || steps < 0 || steps > capacity) return VELOCITY_AA_REJECT("bad_counts", count, steps);
			if ((count > 0 && !velocity::game::repeated_valid(command.message.m_input_history)) || !velocity::game::repeated_valid(base_->m_subtick_moves)) return VELOCITY_AA_REJECT("invalid_repeated", count, steps);
			if (quant && on_ground) {
				constexpr int max_quant_steps = 6;
				if (!quant->layout || !quant->functions || !std::isfinite(quant->previous.x) || !std::isfinite(quant->previous.y) || steps + max_quant_steps > capacity) return VELOCITY_AA_REJECT("quant_params", steps, capacity);
				const int original_size=base_->m_subtick_moves.m_current_size;
				for (int i=0; i<max_quant_steps; ++i) if (!velocity::game::acquire_command_step(base_->m_subtick_moves,*quant->layout,*quant->functions)) {
					base_->m_subtick_moves.m_current_size=original_size; return VELOCITY_AA_REJECT("quant_alloc", i, steps);
				}
				base_->m_subtick_moves.m_current_size=original_size;
			}
			view_=proto::impl_ptr<proto::msg_qangle>(base_->m_viewangles);
			const auto move=antiaim_logic::correct_movement(quant && quant->camera_movement ? quant->camera_yaw.value_or(camera.y) : camera.y,angles.y,quant && quant->camera_movement ? quant->camera_movement->x : base_->forwardmove(),quant && quant->camera_movement ? quant->camera_movement->y : base_->leftmove());
			if (!view_ || !move) return VELOCITY_AA_REJECT("no_view_or_move");
			for (int i=0;i<count;++i) {
				auto* entry=command.message.mutable_input_history(i);
				if (!entry || !entry->m_view_angles) return VELOCITY_AA_REJECT("bad_history_entry", i, count);
				auto* view=proto::impl_ptr<proto::msg_qangle>(entry->m_view_angles);
				if (!view) return VELOCITY_AA_REJECT("bad_history_view", i, count);
				histories_[i]={entry,*entry,view,*view};
			}
			for (int i=0;i<steps;++i) {
				auto* step=base_->mutable_subtick_moves(i);
				if (!step) return VELOCITY_AA_REJECT("step_null", i, steps);
				if ((step->button() & actions) && step->pressed()) return VELOCITY_AA_REJECT("step_action", i, steps, step->button(), step->when());
				if (!std::isfinite(step->analog_forward_delta()) || !std::isfinite(step->analog_left_delta())) return VELOCITY_AA_REJECT("step_nonfinite", i, steps);
				steps_[i]={step,*step}; old_step_order_[i]=base_->m_subtick_moves.m_rep->elements[i];
			}
			step_order_count_=steps+(quant && on_ground ? 6 : 0);
			for (int i=0;i<step_order_count_;++i) old_step_order_[i]=base_->m_subtick_moves.m_rep->elements[i];
			old_base_=*base_; old_view_=*view_; buttons_=&command.buttons; old_buttons_=command.buttons;
			buttons_pb_=proto::impl_ptr<proto::in_button_state_pb>(base_->m_buttons_pb);
			if (buttons_pb_) old_buttons_pb_=*buttons_pb_;
			history_count_=count; step_count_=steps; applied_=true;
			auto resolved_move = *move;
			if (!on_ground) {
				const float peak = std::max(std::abs(resolved_move.x), std::abs(resolved_move.y));
				if (peak > 1.f) { resolved_move.x /= peak; resolved_move.y /= peak; }
			}
			base_->set_forwardmove(resolved_move.x); base_->set_leftmove(resolved_move.y);
			constexpr std::uint64_t directions=cstypes::command_buttons::in_forward|cstypes::command_buttons::in_back|cstypes::command_buttons::in_moveleft|cstypes::command_buttons::in_moveright;
			const auto update_direction_buttons = [&](float fw, float lm) {
				const auto old = old_buttons_.value;
				command.buttons.value = velocity::game::command_direction_buttons(old, fw, lm);
				if (previous_directions)
					command.buttons.changed = (old_buttons_.changed & ~directions) | ((*previous_directions ^ command.buttons.value) & directions);
				else
					command.buttons.changed = old_buttons_.changed | ((old ^ command.buttons.value) & directions);
			};
			if (on_ground || std::abs(std::remainder(camera.y-angles.y,360.f)) > .0001f) {
				update_direction_buttons(resolved_move.x, resolved_move.y);
			}
			auto* base_view=base_->mutable_viewangles();
			base_view->set_x(angles.x); base_view->set_y(angles.y); base_view->set_z(angles.z);
			for (int i=0;i<count;++i) { auto* v=histories_[i].entry->mutable_view_angles(); v->set_x(angles.x); v->set_y(angles.y); v->set_z(angles.z); }
			math::vector3 old_f{},old_r{},new_f{},new_r{};
			math::helpers::angle_vectors_2d(camera.y,old_f,old_r); math::helpers::angle_vectors_2d(angles.y,new_f,new_r);
			if (std::abs(std::remainder(camera.y-angles.y,360.f)) > .0001f) for (int i=0;i<steps;++i) {
				auto* step=steps_[i].step;
				if (!(step->m_has_bits.bits[0] & 0x18u)) continue;
				const auto world=old_f*step->analog_forward_delta()+old_r*step->analog_left_delta();
				step->set_analog_forward_delta(new_f.dot(world)); step->set_analog_left_delta(new_r.dot(world));
			}
			if (quant && on_ground) {
				const auto fw=move->x, lm=move->y;
				const auto major=std::max(std::abs(fw),std::abs(lm)), minor=std::min(std::abs(fw),std::abs(lm));
				{
					constexpr float q=.70710678118f;
					const float diagonal_time=major > .0001f ? minor/(q*major+(1.f-q)*minor) : 0.f;
					const float duty=std::clamp(std::hypot(fw,lm),0.f,1.f);
					const math::vector2 diagonal{fw>=0.f?1.f:-1.f,lm>=0.f?1.f:-1.f};
					const math::vector2 axis=std::abs(fw)>=std::abs(lm)?math::vector2{diagonal.x,0.f}:math::vector2{0.f,diagonal.y};
					std::array<proto::subtick_move_step,24> schedule{}; int count=0;
					const auto initial=major<=.0001f ? math::vector2{} : diagonal_time>=.99999f ? diagonal : axis;
					math::vector2 previous{std::clamp(quant->previous.x,-1.f,1.f),std::clamp(quant->previous.y,-1.f,1.f)};
					const auto emit=[&](float when,math::vector2 value) { auto& step=schedule[count++]; step.set_when(when); step.set_analog_forward_delta(value.x-previous.x); step.set_analog_left_delta(value.y-previous.y); previous=value; };
					bool jumping=(command.buttons.value | command.buttons.changed) & cstypes::command_buttons::in_jump;
					for (int i=0;i<step_count_;++i) jumping |= (steps_[i].old.button() & cstypes::command_buttons::in_jump) != 0;
					const int cycles=major <= .0001f || jumping ? 1 : 2;
					for (int i=0;i<cycles;++i) {
						const float start=float(i)/float(cycles);
						emit(start,initial);
						if (diagonal_time>.00001f && diagonal_time<.99999f) emit(start+duty*(1.f-diagonal_time)/float(cycles),diagonal);
						if (major>.0001f && duty<.99999f) emit(start+duty/float(cycles),{});
					}
					if (!velocity::game::replace_command_steps(*base_,*quant->layout,*quant->functions,0x618,0x18,std::span{schedule.data(),std::size_t(count)})) { rollback(); return VELOCITY_AA_REJECT("quant_replace", count, steps); }
					base_->set_forwardmove(previous.x); base_->set_leftmove(previous.y);
					update_direction_buttons(previous.x, previous.y);
				}
			}
#undef VELOCITY_AA_REJECT
			return true;
		}
		void commit() { applied_=false; }
		void rollback() {
			if (!applied_) return;
			for (int i=0;i<step_count_;++i) *steps_[i].step=steps_[i].old;
			for (int i=0;i<step_order_count_;++i) base_->m_subtick_moves.m_rep->elements[i]=old_step_order_[i];
			for (int i=0;i<history_count_;++i) { *histories_[i].angles=histories_[i].old_angles; *histories_[i].entry=histories_[i].old; }
			if (buttons_pb_) *buttons_pb_=old_buttons_pb_;
			*buttons_=old_buttons_;
			*view_=old_view_; *base_=old_base_; applied_=false;
		}
	};
}
