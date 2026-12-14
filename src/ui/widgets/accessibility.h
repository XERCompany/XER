#pragma once

// Accessibility tree extraction — the data layer between the widget
// tree and platform screen-reader bridges.
//
// A custom-rendered toolkit is invisible to assistive technology by
// default: nothing in the OS knows a button is a button. The fix is a
// tree of accessible nodes parallel to the widget tree, each carrying
// role, name, state and geometry — the same model as the browser's
// accessibility tree. This header defines that model and extracts it
// from live widgets; the per-platform bridges (UIA on Windows,
// AT-SPI on Linux, AX on macOS) consume it, and each is a thin mapping
// once this layer exists.
//
// Roles follow the WAI-ARIA core ontology — using the web vocabulary
// keeps the mapping tables obvious for everyone.

#include <memory>
#include <string>
#include <vector>

#include "layout/geometry.h"

namespace XER::UI::Widgets {

class Widget;

enum class A11yRole {
	None,
	Button,
	Checkbox,
	Dialog,
	Label,
	Link,
	List,
	ListItem,
	Menu,
	MenuItem,
	ProgressBar,
	Radio,
	ScrollArea,
	Slider,
	TabList,
	Tab,
	TextInput,
	Tree,
	TreeItem,
	Window,
};

struct A11yNode {
	A11yRole role = A11yRole::None;
	std::string name;        // human-readable label, never the role name
	std::string value;       // text inputs, sliders, progress values
	Layout::Rect bounds{};   // in window client coordinates
	bool focused = false;
	bool disabled = false;
	bool checked = false;    // tri-state collapses: unchecked == false
	float range_min = 0.0f;  // sliders/progress
	float range_max = 0.0f;
	float range_value = 0.0f;
	std::vector<std::unique_ptr<A11yNode>> children;
};

// Builds the accessibility snapshot for a widget subtree. Widgets
// report their own role/name/state through the virtual hooks below;
// unknown widgets degrade to None with children intact — the tree is
// still navigable, just less specific.
std::unique_ptr<A11yNode> BuildA11yTree(
    const std::shared_ptr<Widget>& root);

} // namespace XER::UI::Widgets
