// wgodot-changes::file
#include "openxr_interface.h"

void OpenXRInterface::reset_tracker_input(Tracker *p_tracker) {
	for (Action *action : p_tracker->actions) {
		switch (action->action_type) {
			case OpenXRAction::OPENXR_ACTION_BOOL:
				p_tracker->controller_tracker->set_input(action->action_name, false);
				break;
			case OpenXRAction::OPENXR_ACTION_FLOAT:
				p_tracker->controller_tracker->set_input(action->action_name, 0.0);
				break;
			case OpenXRAction::OPENXR_ACTION_VECTOR2:
				p_tracker->controller_tracker->set_input(action->action_name, Vector2());
				break;
			case OpenXRAction::OPENXR_ACTION_POSE:
				if (p_tracker->controller_tracker->has_pose(action->action_name)) {
					p_tracker->controller_tracker->invalidate_pose(action->action_name);
				}
				break;
			default:
				break;
		}
	}
}
