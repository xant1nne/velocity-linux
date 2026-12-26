#pragma once
#include <core/systems/commands.hpp>
#include <optional>
#include <vector>

namespace velocity::game {
	// Arena allocations stay with the engine. Only the command's published
	// fields, child values and repeated-field order are restored on rejection.
	class command_checkpoint {
		template<class T> struct saved {
			T* pointer{};
			std::optional<T> value;
			bool capture(T* p) {
				pointer=p;
				if (!p) return true;
				value=memory::safe_read<T>(reinterpret_cast<std::uintptr_t>(p));
				return value.has_value();
			}
			void restore() const { if (pointer && value) (void)memory::safe_write(reinterpret_cast<std::uintptr_t>(pointer),*value); }
		};
		struct history {
			saved<proto::input_history_entry> entry;
			saved<proto::msg_qangle> view, target_angles;
			saved<proto::msg_vector> head, position;
			saved<proto::interpolation_info> server0, server1;
			saved<proto::interpolation_info_cl> client;
			bool capture(proto::input_history_entry* p) {
				return p && entry.capture(p) && view.capture(proto::impl_ptr<proto::msg_qangle>(p->m_view_angles)) &&
					target_angles.capture(proto::impl_ptr<proto::msg_qangle>(p->m_target_abs_ang_check)) &&
					head.capture(proto::impl_ptr<proto::msg_vector>(p->m_target_head_pos_check)) &&
					position.capture(proto::impl_ptr<proto::msg_vector>(p->m_target_abs_pos_check)) &&
					server0.capture(proto::impl_ptr<proto::interpolation_info>(p->m_sv_interp0)) &&
					server1.capture(proto::impl_ptr<proto::interpolation_info>(p->m_sv_interp1)) &&
					client.capture(proto::impl_ptr<proto::interpolation_info_cl>(p->m_cl_interp));
			}
			void restore() const { view.restore(); target_angles.restore(); head.restore(); position.restore(); server0.restore(); server1.restore(); client.restore(); entry.restore(); }
		};
		native_command& command_;
		proto::csgo_usercmd_pb message_;
		command_buttons buttons_;
		saved<proto::base_usercmd_pb> base_;
		saved<proto::msg_qangle> view_;
		saved<proto::in_button_state_pb> protobuf_buttons_;
		std::vector<history> histories_;
		std::vector<saved<proto::subtick_move_step>> steps_;
		std::vector<void*> order_;
		bool ready_{}, committed_{};
	public:
		explicit command_checkpoint(native_command& command): command_(command), message_(command.message), buttons_(command.buttons) {
			auto* base=proto::impl_ptr<proto::base_usercmd_pb>(command.message.m_base);
			if (!base || !base_.capture(base) || !repeated_valid(base->m_subtick_moves) ||
				!repeated_valid(command.message.m_input_history)) return;
			const int count=command.message.input_history_size(), steps=base->subtick_moves_size();
			if (count<0 || count>64 || steps<0 || steps>64 ||
				!view_.capture(proto::impl_ptr<proto::msg_qangle>(base->m_viewangles)) ||
				!protobuf_buttons_.capture(proto::impl_ptr<proto::in_button_state_pb>(base->m_buttons_pb))) return;
			histories_.resize(count); steps_.resize(steps); order_.resize(steps);
			for (int i=0;i<count;++i) if (!histories_[i].capture(command.message.mutable_input_history(i))) return;
			for (int i=0;i<steps;++i) {
				if (!steps_[i].capture(base->mutable_subtick_moves(i))) return;
				order_[i]=base->m_subtick_moves.m_rep->elements[i];
			}
			ready_=true;
		}
		command_checkpoint(const command_checkpoint&)=delete;
		command_checkpoint& operator=(const command_checkpoint&)=delete;
		[[nodiscard]] bool ready() const { return ready_; }
		void commit() { if (ready_) committed_=true; }
		~command_checkpoint() {
			if (!ready_ || committed_) return;
			for (const auto& entry:histories_) entry.restore();
			for (const auto& step:steps_) step.restore();
			view_.restore(); protobuf_buttons_.restore();
			auto moves=base_.pointer->m_subtick_moves;
			base_.restore();
			// An append can grow the arena-owned backing array. Keep its capacity
			// while making newly allocated entries unreachable from this command.
			if (repeated_valid(moves) && moves.m_total_size >= int(order_.size())) {
				moves.m_current_size=int(order_.size());
				for (std::size_t i=0;i<order_.size();++i) moves.m_rep->elements[i]=order_[i];
				base_.pointer->m_subtick_moves=moves;
			}
			command_.message=message_; command_.buttons=buttons_;
		}
	};
}
