#pragma once

#include <cstddef>

class JsonVariant;
class JsonObject;

class JsonArray
{
public:
    struct Iterator
    {
        JsonVariant operator*() const;
        Iterator& operator++() { return *this; }
        bool operator!=(const Iterator&) const { return false; }
    };
    Iterator begin() const { return {}; }
    Iterator end() const { return {}; }
};

class JsonVariant
{
public:
    template <typename T> T as() const { return {}; }
    operator JsonObject() const;
};

inline JsonVariant JsonArray::Iterator::operator*() const { return {}; }

class JsonObject
{
public:
    bool containsKey(const char*) const { return false; }
    JsonVariant operator[](const char*) const { return {}; }
};

inline JsonVariant::operator JsonObject() const { return {}; }

class JsonDocument
{
public:
    template <typename T> T as() const { return {}; }
    template <typename T> bool is() const { return false; }
};

struct DeserializationError
{
    enum Code { Ok, Invalid };
    Code code = Invalid;
    operator Code() const { return code; }
};

template <typename T>
DeserializationError deserializeJson(JsonDocument&, const T&) { return {}; }
