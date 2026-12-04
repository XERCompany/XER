// v8_embed.h — pure-C interface to the embedded V8 engine inside ASF.
// The implementation is compiled against chromium libc++ (v8 ABI), while
// the ASF core uses libstdc++ (libclang ABI) — therefore this boundary is
// C-only: no std types may cross it.
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// Executes script_source in a fresh V8 isolate with the global `analysis`
// object set to the parsed analysis_json (jsoncpp output of ASF) and a
// global print() function. Returns a malloc'd UTF-8 string with the script
// result (or error text, with *ok set to false). Caller frees via
// ttjs_free_string(). Never returns null.
char* ttjs_eval(const char* script_source, const char* analysis_json,
                int* ok);
void ttjs_free_string(char* s);

#ifdef __cplusplus
}
#endif
