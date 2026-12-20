#include "ecosystem/ecosystem_manifest_args.h"

#include <string_view>

std::vector<std::string> EcoSystemManifestArgs::Split(const std::string& text) {
    std::vector<std::string> out;
    std::string token;
    bool started = false;
    char quote = '\0';

    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];

        if (quote != '\0') {
            if (c == quote) {
                quote = '\0';
            } else {
                token.push_back(c);
            }
            continue;
        }

        if (c == '\'' || c == '"') {
            started = true;
            quote = c;
            continue;
        }

        if (std::string_view(" \t\r\n\f\v").find(c) != std::string_view::npos) {
            if (started) {
                started = false;
                out.push_back(token);
                token.clear();
            }
            continue;
        }

        started = true;
        token.push_back(c);
    }

    if (started) {
        out.push_back(token);
    }

    return out;
}
