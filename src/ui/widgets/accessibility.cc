#include "accessibility.h"

#include "widgets/button.h"
#include "widgets/checkbox.h"
#include "widgets/label.h"
#include "widgets/slider.h"
#include "widgets/text_input.h"
#include "widgets/widget.h"

namespace XER::UI::Widgets {

namespace {

// Type-based role resolution. New widget classes plug in here — the
// alternative (virtual methods on every widget) touches 95 files for
// the same effect, so the mapping lives in one place.
A11yRole RoleOf(const Widget& w) {
	if (dynamic_cast<const Button*>(&w) != nullptr) return A11yRole::Button;
	if (dynamic_cast<const Checkbox*>(&w) != nullptr) return A11yRole::Checkbox;
	if (dynamic_cast<const Label*>(&w) != nullptr) return A11yRole::Label;
	if (dynamic_cast<const Slider*>(&w) != nullptr) return A11yRole::Slider;
	if (dynamic_cast<const TextInput*>(&w) != nullptr) return A11yRole::TextInput;
	return A11yRole::None;
}

std::string NameOf(const Widget& w) {
	if (const auto* b = dynamic_cast<const Button*>(&w)) {
		return b->GetText();
	}
	if (const auto* l = dynamic_cast<const Label*>(&w)) {
		return l->GetText();
	}
	return {};
}

} // namespace

std::unique_ptr<A11yNode> BuildA11yTree(const std::shared_ptr<Widget>& root) {
	if (root == nullptr) {
		return nullptr;
	}
	auto node = std::make_unique<A11yNode>();
	node->role = RoleOf(*root);
	node->name = NameOf(*root);
	node->bounds = root->GetBounds();
	node->focused = root->IsFocused();
	// Sliders carry range semantics — the single most important
	// accessible value pattern in audio apps.
	if (const auto* s = dynamic_cast<const Slider*>(root.get())) {
		node->range_min = s->GetMinimum();
		node->range_max = s->GetMaximum();
		node->range_value = s->GetValue();
	}
	for (const auto& child : root->GetChildren()) {
		auto child_node = BuildA11yTree(child);
		if (child_node != nullptr) {
			node->children.push_back(std::move(child_node));
		}
	}
	return node;
}

} // namespace XER::UI::Widgets
