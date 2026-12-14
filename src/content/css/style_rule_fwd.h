/**
 * style_rule_fwd.h — forward declaration of StyleDeclaration so
 * computed_style.h does not need the full rule header.
 */
#pragma once

#include <string>

namespace XER::Content::CSS {

struct StyleDeclaration {
    std::string property;
    std::string value;
    // CSS cascade: !important declarations form a higher cascade tier —
    // they beat every normal declaration regardless of specificity.
    bool important = false;
};

}  // namespace XER::Content::CSS
