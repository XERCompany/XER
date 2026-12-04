// convert.h — the real CPPToV8 / V8ToCPP conversion API of the ttjs
// transfer system. Template-based two-way conversion between C++ types
// and v8::Value. All ttjs machinery (generated bindings, embedded ASF
// runtime) converts exclusively through these functions.
//
// Compiled with the v8 ABI toolchain (chromium clang + libc++).
#pragma once
#include <v8.h>
#include <string>
#include <vector>
#include <map>
#include <type_traits>

namespace asf::ttjs {

namespace detail {

inline v8::Local<v8::String> ToV8String(v8::Isolate* isolate,
                                        const char* data, size_t len) {
    return v8::String::NewFromUtf8(isolate, data, v8::NewStringType::kNormal,
                                   static_cast<int>(len))
        .ToLocalChecked();
}

inline std::string ToStdString(v8::Isolate* isolate,
                               v8::Local<v8::Value> value) {
    v8::String::Utf8Value utf8(isolate, value);
    return *utf8 ? *utf8 : "";
}

}  // namespace detail

// ---------------------------------------------------------------------------
// Primary conversion points. Overloaded by template specialization of
// Converter<T>; new user types specialize Converter and both directions
// light up.
// ---------------------------------------------------------------------------

template <typename T, typename Enable = void>
struct Converter;

template <typename T>
v8::Local<v8::Value> CPPToV8(v8::Isolate* isolate, const T& value) {
    return Converter<std::decay_t<T>>::ToV8(isolate, value);
}

template <typename T>
bool V8ToCPP(v8::Isolate* isolate, v8::Local<v8::Value> value, T* out) {
    return Converter<std::decay_t<T>>::FromV8(isolate, value, out);
}

// string literals — char arrays decay straight to v8::String
template <size_t N>
v8::Local<v8::Value> CPPToV8(v8::Isolate* isolate, const char (&value)[N]) {
    return detail::ToV8String(isolate, value, N - 1);
}

// void marker for function returns
struct VoidReturn {};

// bool
template <>
struct Converter<bool> {
    static v8::Local<v8::Value> ToV8(v8::Isolate* isolate, bool v) {
        return v8::Boolean::New(isolate, v);
    }
    static bool FromV8(v8::Isolate* isolate, v8::Local<v8::Value> v, bool* out) {
        if (!v->IsBoolean() && !v->IsNumber()) return false;
        *out = v->BooleanValue(isolate);
        return true;
    }
};

// integral types (except bool)
template <typename T>
struct Converter<T, std::enable_if_t<std::is_integral_v<T> &&
                                     !std::is_same_v<T, bool>>> {
    static v8::Local<v8::Value> ToV8(v8::Isolate* isolate, T v) {
        if constexpr (std::is_signed_v<T> && sizeof(T) <= 4)
            return v8::Integer::New(isolate, static_cast<int32_t>(v));
        else if constexpr (!std::is_signed_v<T> && sizeof(T) <= 4)
            return v8::Integer::NewFromUnsigned(isolate, static_cast<uint32_t>(v));
        else
            return v8::Number::New(isolate, static_cast<double>(v));
    }
    static bool FromV8(v8::Isolate* isolate, v8::Local<v8::Value> v, T* out) {
        if (!v->IsNumber() && !v->IsBoolean() && !v->IsBigInt()) return false;
        *out = static_cast<T>(v->NumberValue(isolate->GetCurrentContext())
                                  .FromMaybe(0.0));
        return true;
    }
};

// floating point
template <typename T>
struct Converter<T, std::enable_if_t<std::is_floating_point_v<T>>> {
    static v8::Local<v8::Value> ToV8(v8::Isolate* isolate, T v) {
        return v8::Number::New(isolate, static_cast<double>(v));
    }
    static bool FromV8(v8::Isolate* isolate, v8::Local<v8::Value> v, T* out) {
        if (!v->IsNumber()) return false;
        *out = static_cast<T>(v->NumberValue(isolate->GetCurrentContext())
                                  .FromMaybe(0.0));
        return true;
    }
};

// std::string
template <>
struct Converter<std::string> {
    static v8::Local<v8::Value> ToV8(v8::Isolate* isolate, const std::string& v) {
        return detail::ToV8String(isolate, v.data(), v.size());
    }
    static bool FromV8(v8::Isolate* isolate, v8::Local<v8::Value> v,
                       std::string* out) {
        if (!v->IsString()) return false;
        *out = detail::ToStdString(isolate, v);
        return true;
    }
};

// C strings — outgoing only (no owning storage for the reverse)
template <>
struct Converter<const char*> {
    static v8::Local<v8::Value> ToV8(v8::Isolate* isolate, const char* v) {
        return detail::ToV8String(isolate, v ? v : "", v ? strlen(v) : 0);
    }
};

// std::vector<T> <-> JS Array
template <typename T>
struct Converter<std::vector<T>> {
    static v8::Local<v8::Value> ToV8(v8::Isolate* isolate,
                                     const std::vector<T>& vec) {
        v8::Local<v8::Context> ctx = isolate->GetCurrentContext();
        v8::Local<v8::Array> arr = v8::Array::New(isolate, vec.size());
        for (size_t i = 0; i < vec.size(); ++i)
            arr->Set(ctx, static_cast<uint32_t>(i), CPPToV8(isolate, vec[i]))
                .Check();
        return arr;
    }
    static bool FromV8(v8::Isolate* isolate, v8::Local<v8::Value> v,
                       std::vector<T>* out) {
        if (!v->IsArray()) return false;
        v8::Local<v8::Context> ctx = isolate->GetCurrentContext();
        v8::Local<v8::Array> arr = v.As<v8::Array>();
        out->clear();
        out->reserve(arr->Length());
        for (uint32_t i = 0; i < arr->Length(); ++i) {
            T elem{};
            v8::Local<v8::Value> item;
            if (!arr->Get(ctx, i).ToLocal(&item) ||
                !V8ToCPP(isolate, item, &elem))
                return false;
            out->push_back(std::move(elem));
        }
        return true;
    }
};

// std::map<std::string, T> <-> JS object
template <typename T>
struct Converter<std::map<std::string, T>> {
    static v8::Local<v8::Value> ToV8(v8::Isolate* isolate,
                                     const std::map<std::string, T>& map) {
        v8::Local<v8::Context> ctx = isolate->GetCurrentContext();
        v8::Local<v8::Object> obj = v8::Object::New(isolate);
        for (const auto& [key, val] : map)
            obj->Set(ctx, detail::ToV8String(isolate, key.data(), key.size()),
                     CPPToV8(isolate, val))
                .Check();
        return obj;
    }
    static bool FromV8(v8::Isolate* isolate, v8::Local<v8::Value> v,
                       std::map<std::string, T>* out) {
        if (!v->IsObject() || v->IsArray()) return false;
        v8::Local<v8::Context> ctx = isolate->GetCurrentContext();
        v8::Local<v8::Object> obj = v.As<v8::Object>();
        v8::Local<v8::Array> keys;
        if (!obj->GetOwnPropertyNames(ctx).ToLocal(&keys)) return false;
        out->clear();
        for (uint32_t i = 0; i < keys->Length(); ++i) {
            v8::Local<v8::Value> k, val;
            if (!keys->Get(ctx, i).ToLocal(&k) ||
                !obj->Get(ctx, k).ToLocal(&val))
                return false;
            std::string key;
            T elem{};
            if (!V8ToCPP(isolate, k, &key) || !V8ToCPP(isolate, val, &elem))
                return false;
            (*out)[std::move(key)] = std::move(elem);
        }
        return true;
    }
};

// raw pointers to user types — opaque v8::External round-trip.
template <typename T>
struct Converter<T*, std::enable_if_t<!std::is_void_v<T>>> {
    static v8::Local<v8::Value> ToV8(v8::Isolate* isolate, T* v) {
        return v8::External::New(isolate, static_cast<void*>(v),
                             v8::kExternalPointerTypeTagDefault);
    }
    static bool FromV8(v8::Isolate* isolate, v8::Local<v8::Value> v, T** out) {
        if (!v->IsExternal()) return false;
        *out = static_cast<T*>(
            v8::External::Cast(*v)->Value(v8::kExternalPointerTypeTagDefault));
        return true;
    }
};

// ---------------------------------------------------------------------------
// Call machinery: wrap a free function into v8::FunctionCallback through
// CPPToV8/V8ToCPP for every parameter and the return.
// ---------------------------------------------------------------------------

template <typename R, typename... Args, size_t... I>
void InvokeImpl(R (*fn)(Args...), const v8::FunctionCallbackInfo<v8::Value>& info,
                std::index_sequence<I...>) {
    v8::Isolate* isolate = info.GetIsolate();
    std::tuple<std::decay_t<Args>...> storage;
    bool ok = (V8ToCPP(isolate, info[I], &std::get<I>(storage)) && ...);
    if (!ok) {
        isolate->ThrowException(detail::ToV8String(
            isolate, "argument conversion failed", 26));
        return;
    }
    if constexpr (std::is_void_v<R>) {
        fn(std::get<I>(storage)...);
    } else {
        R result = fn(std::get<I>(storage)...);
        info.GetReturnValue().Set(CPPToV8(isolate, result));
    }
}

// Wraps fn into a v8::FunctionTemplate. Use:
//   tpl->GetFunction(ctx) — a callable that marshals through CPPToV8/V8ToCPP.
template <typename R, typename... Args>
v8::Local<v8::FunctionTemplate> WrapFunction(v8::Isolate* isolate,
                                             R (*fn)(Args...)) {
    return v8::FunctionTemplate::New(
        isolate,
        [](const v8::FunctionCallbackInfo<v8::Value>& info) {
            auto fn = reinterpret_cast<R (*)(Args...)>( 
                info.Data().As<v8::External>()->Value(
                    v8::kExternalPointerTypeTagDefault));
            InvokeImpl<R, Args...>(fn, info,
                                   std::make_index_sequence<sizeof...(Args)>{});
        },
        v8::External::New(isolate, reinterpret_cast<void*>(fn),
            v8::kExternalPointerTypeTagDefault));
}

}  // namespace asf::ttjs
