#pragma once
#include "../../Source/VoidScript/Core/VEUtils.h"
#include <stdio.h>
#include <stdint.h>
#include <errno.h>
#include <limits.h>
#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <direct.h>
#else
#include <dlfcn.h>
#include <unistd.h>
#include <sys/stat.h>
#include <dirent.h>
#endif
struct VEReflectTool
{
    using Text = VEUtils::String;
    template <class T> using Array = VEUtils::Array<T>;
};
namespace ReflectTool
{
    using Text = VEReflectTool::Text;
    template <class T> using Array = VEReflectTool::Array<T>;
    inline bool Eq(const Text& a, const char* b)
    {
        return a.Equals(Text(b));
    }
    inline Text operator+(const Text& a, const Text& b)
    {
        Text out = a;
        out.Append(b);
        return out;
    }
    inline Text operator+(const Text& a, const char* b)
    {
        Text out = a;
        out.Append(b);
        return out;
    }
    inline Text operator+(const char* a, const Text& b)
    {
        Text out(a);
        out.Append(b);
        return out;
    }
    inline Text Num(int64_t n)
    {
        char b[32];
        snprintf(b, sizeof(b), "%lld", static_cast<long long>(n));
        return Text(b);
    }
    inline Text UNum(uint64_t n)
    {
        char b[32];
        snprintf(b, sizeof(b), "%llu", static_cast<unsigned long long>(n));
        return Text(b);
    }
    inline bool Starts(const Text& t, const char* prefix)
    {
        return !strncmp(t.CStr(), prefix, strlen(prefix));
    }
    inline bool Ends(const Text& t, const char* suffix)
    {
        size_t n = strlen(suffix);
        return t.Length() >= n && !strcmp(t.CStr() + t.Length() - n, suffix);
    }
    inline Text Replace(Text text, const Text& from, const Text& to)
    {
        if (from.IsEmpty())
            return text;
        Text out;
        size_t at = 0;
        while (at < text.Length())
        {
            const char* match = strstr(text.CStr() + at, from.CStr());
            if (!match)
            {
                out.Append(text.CStr() + at);
                break;
            }
            size_t pos = size_t(match - text.CStr());
            out.Append(text.CStr() + at, pos - at);
            out.Append(to);
            at = pos + from.Length();
        }
        return out;
    }
    inline Text Trim(Text t)
    {
        size_t a = 0, b = t.Length();
        while (a < b && (unsigned char)t[a] <= 32)
            ++a;
        while (b > a && (unsigned char)t[b - 1] <= 32)
            --b;
        return t.Substring(a, b - a);
    }
    inline Text Normal(Text path)
    {
        return Replace(path, Text("\\"), Text("/"));
    }
    inline Text Parent(const Text& p)
    {
        Text t = Normal(p);
        size_t n = t.Length();
        while (n && t[n - 1] != '/')
            --n;
        return n ? t.Substring(0, n - 1) : Text(".");
    }
    inline Text Base(const Text& p)
    {
        Text t = Normal(p);
        size_t n = t.Length();
        while (n && t[n - 1] != '/')
            --n;
        return t.Substring(n);
    }
#if defined(_WIN32)
    inline Array<wchar_t> Wide(const Text& text)
    {
        int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.CStr(), -1, nullptr, 0);
        if (!count)
            throw Text("Invalid UTF-8 path");
        Array<wchar_t> out;
        out.Resize(size_t(count));
        if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.CStr(), -1, out.Data(), count))
            throw Text("Cannot convert UTF-8 path");
        return out;
    }
    inline Text Narrow(const wchar_t* text)
    {
        int count = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text, -1, nullptr, 0, nullptr, nullptr);
        if (!count)
            throw Text("Invalid UTF-16 path");
        Array<char> out;
        out.Resize(size_t(count));
        WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text, -1, out.Data(), count, nullptr, nullptr);
        return Text(out.Data());
    }
#endif
    inline bool AbsolutePath(const Text& t)
    {
        return t.Length() && (t[0] == '/' || (t.Length() > 1 && t[1] == ':'));
    }
    inline Text Absolute(const Text& p, const Text& base = Text())
    {
        Text value = AbsolutePath(p) ? p : base.IsEmpty() ? p : base + "/" + p;
#if defined(_WIN32)
        auto wide = Wide(value);
        wchar_t* full = _wfullpath(nullptr, wide.Data(), 0);
        if (!full)
            throw Text("Cannot resolve path: ") + value;
        Text result = Normal(Narrow(full));
        free(full);
        return result;
#else
        char cwd[PATH_MAX];
        if (!AbsolutePath(value))
        {
            if (!getcwd(cwd, sizeof(cwd)))
                throw Text("Cannot read working directory");
            value = Text(cwd) + "/" + value;
        }
        char* full = realpath(value.CStr(), nullptr);
        if (full)
        {
            Text out = Normal(Text(full));
            free(full);
            return out;
        }
        return Normal(value);
#endif
    }
    inline FILE* Open(const Text& path, const char* mode)
    {
#if defined(_WIN32)
        auto p = Wide(path), m = Wide(Text(mode));
        return _wfopen(p.Data(), m.Data());
#else
        return fopen(path.CStr(), mode);
#endif
    }
    inline bool Exists(const Text& p)
    {
        FILE* f = Open(p, "rb");
        if (!f)
            return false;
        fclose(f);
        return true;
    }
    inline bool Directory(const Text& p)
    {
#if defined(_WIN32)
        DWORD a = GetFileAttributesW(Wide(p).Data());
        return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
#else
        struct stat s{};
        return !stat(p.CStr(), &s) && S_ISDIR(s.st_mode);
#endif
    }
    inline void MakeDir(const Text& path)
    {
        if (path.IsEmpty() || Directory(path))
            return;
        Text parent = Parent(path);
        if (!parent.Equals(path))
            MakeDir(parent);
#if defined(_WIN32)
        if (_wmkdir(Wide(path).Data()) && errno != EEXIST)
            throw Text("Cannot create directory: ") + path;
#else
        if (mkdir(path.CStr(), 0777) && errno != EEXIST)
            throw Text("Cannot create directory: ") + path;
#endif
    }
    inline Text Read(const Text& path)
    {
        FILE* f = Open(path, "rb");
        if (!f)
            throw Text("Cannot read: ") + path;
        Text text;
        char bytes[16384];
        size_t n;
        while ((n = fread(bytes, 1, sizeof(bytes), f)))
            text.Append(bytes, n);
        bool fail = ferror(f);
        fclose(f);
        if (fail)
            throw Text("Read failed: ") + path;
        return text;
    }
    inline void Write(const Text& path, const Text& text)
    {
        if (Exists(path) && Read(path).Equals(text))
            return;
        MakeDir(Parent(path));
        Text temp = path + ".tmp";
        FILE* f = Open(temp, "wb");
        if (!f)
            throw Text("Cannot write: ") + temp;
        bool okay = fwrite(text.CStr(), 1, text.Length(), f) == text.Length();
        if (fclose(f))
            okay = false;
        if (!okay)
        {
            remove(temp.CStr());
            throw Text("Write failed: ") + temp;
        }
#if defined(_WIN32)
        if (!MoveFileExW(Wide(temp).Data(), Wide(path).Data(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            throw Text("Cannot install output: ") + path;
#else
        if (rename(temp.CStr(), path.CStr()))
            throw Text("Cannot install output: ") + path;
#endif
    }
    inline uint64_t Hash(const Text& t, uint64_t value = UINT64_C(14695981039346656037))
    {
        for (size_t n = 0; n < t.Length(); ++n)
        {
            value ^= (unsigned char)t[n];
            value *= UINT64_C(1099511628211);
        }
        return value ? value : 1;
    }
    inline Text Fingerprint(const Text& t)
    {
        char s[24];
        snprintf(s, sizeof(s), "%016llx", static_cast<unsigned long long>(Hash(t)));
        return Text(s);
    }
    inline bool Ident(const Text& s)
    {
        if (s.IsEmpty() || !((s[0] >= 'A' && s[0] <= 'Z') || (s[0] >= 'a' && s[0] <= 'z') || s[0] == '_'))
            return false;
        for (size_t n = 1; n < s.Length(); ++n)
            if (!((s[n] >= 'A' && s[n] <= 'Z') || (s[n] >= 'a' && s[n] <= 'z') || (s[n] >= '0' && s[n] <= '9') ||
                  s[n] == '_'))
                return false;
        return true;
    }
    inline bool Pattern(const char* p, const char* s)
    {
        while (*p)
        {
            if (*p == '*')
            {
                while (*p == '*')
                    ++p;
                if (!*p)
                    return true;
                for (; *s; ++s)
                    if (Pattern(p, s))
                        return true;
                return false;
            }
            if (!*s || (*p != '?' && *p != *s))
                return false;
            ++p;
            ++s;
        }
        return !*s;
    }
    inline void AddUnique(Array<Text>& list, const Text& value)
    {
        for (const auto& item : list)
            if (item.Equals(value))
                return;
        list.Add(value);
    }
    inline void Files(const Text& folder, Array<Text>& files, bool recursive = true)
    {
#if defined(_WIN32)
        WIN32_FIND_DATAW data{};
        HANDLE search = FindFirstFileW(Wide(folder + "/*").Data(), &data);
        if (search == INVALID_HANDLE_VALUE)
            return;
        do
        {
            Text name = Narrow(data.cFileName);
            if (Eq(name, ".") || Eq(name, ".."))
                continue;
            Text p = folder + "/" + name;
            if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
            {
                if (recursive)
                    Files(p, files, true);
            }
            else
                files.Add(p);
        } while (FindNextFileW(search, &data));
        FindClose(search);
#else
        DIR* dir = opendir(folder.CStr());
        if (!dir)
            return;
        while (auto* e = readdir(dir))
        {
            if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
                continue;
            Text p = folder + "/" + Text(e->d_name);
            if (Directory(p))
            {
                if (recursive)
                    Files(p, files, true);
            }
            else
                files.Add(p);
        }
        closedir(dir);
#endif
    }
    inline Text Quote(const Text& s)
    {
        Text out("\"");
        const char* digits = "0123456789abcdef";
        for (size_t n = 0; n < s.Length(); ++n)
        {
            unsigned char c = (unsigned char)s[n];
            if (c == '"')
                out.Append("\\\"");
            else if (c == '\\')
                out.Append("\\\\");
            else if (c == '\n')
                out.Append("\\n");
            else if (c == '\r')
                out.Append("\\r");
            else if (c == '\t')
                out.Append("\\t");
            else if (c < 32)
            {
                char x[] = {'\\', 'u', '0', '0', digits[c >> 4], digits[c & 15]};
                out.Append(x, sizeof(x));
            }
            else
                out.Append(s.CStr() + n, 1);
        }
        out.Append("\"");
        return out;
    }
    inline Text Quote(const char* s)
    {
        return Quote(Text(s));
    }
    inline Text Join(const Array<Text>& a, const char* between)
    {
        Text out;
        for (size_t n = 0; n < a.Count(); ++n)
        {
            if (n)
                out.Append(between);
            out.Append(a[n]);
        }
        return out;
    }
    struct Json
    {
        enum Kind
        {
            Null,
            String,
            Number,
            Boolean,
            Object,
            ArrayKind
        } Type = Null;
        Text Value;
        Array<Json> Items;
        Array<Text> Keys;
        static Json Str(const Text& s)
        {
            Json j;
            j.Type = String;
            j.Value = s;
            return j;
        }
        static Json Int(int64_t n)
        {
            Json j;
            j.Type = Number;
            j.Value = Num(n);
            return j;
        }
        static Json UInt(uint64_t n)
        {
            Json j;
            j.Type = Number;
            j.Value = UNum(n);
            return j;
        }
        static Json Bool(bool b)
        {
            Json j;
            j.Type = Boolean;
            j.Value = Text(b ? "true" : "false");
            return j;
        }
        static Json Obj()
        {
            Json j;
            j.Type = Object;
            return j;
        }
        static Json Arr()
        {
            Json j;
            j.Type = ArrayKind;
            return j;
        }
        const Json& operator[](const char* key) const
        {
            for (size_t n = 0; n < Keys.Count(); ++n)
                if (Eq(Keys[n], key))
                    return Items[n];
            static const Json empty;
            return empty;
        }
        Json& operator[](const char* key)
        {
            for (size_t n = 0; n < Keys.Count(); ++n)
                if (Eq(Keys[n], key))
                    return Items[n];
            if (Type == Null)
                Type = Object;
            if (Type != Object)
                throw Text("Expected JSON object");
            Keys.Add(Text(key));
            Items.Add(Json());
            return Items[Items.Count() - 1];
        }
        Text S(const char* key) const
        {
            return (*this)[key].Value;
        }
        int64_t I(const char* key) const
        {
            return strtoll((*this)[key].Value.CStr(), nullptr, 10);
        }
        bool B(const char* key) const
        {
            return Eq((*this)[key].Value, "true");
        }
        bool Has(const char* key) const
        {
            return (*this)[key].Type != Null;
        }
        void Add(Json item)
        {
            if (Type == Null)
                Type = ArrayKind;
            Items.Add(static_cast<Json&&>(item));
        }
        Text Dump() const
        {
            if (Type == Null)
                return Text("null");
            if (Type == String)
                return Quote(Value);
            if (Type == Number || Type == Boolean)
                return Value;
            Text out(Type == Object ? "{" : "[");
            for (size_t n = 0; n < Items.Count(); ++n)
            {
                if (n)
                    out.Append(",");
                if (Type == Object)
                {
                    out.Append(Quote(Keys[n]));
                    out.Append(":");
                }
                out.Append(Items[n].Dump());
            }
            out.Append(Type == Object ? "}" : "]");
            return out;
        }
        struct Reader
        {
            const Text& TextIn;
            size_t At = 0;
            void Space()
            {
                while (At < TextIn.Length() && (unsigned char)TextIn[At] <= 32)
                    ++At;
            }
            char Take()
            {
                if (At >= TextIn.Length())
                    throw Text("Unexpected end of JSON");
                return TextIn[At++];
            }
            void Need(char c)
            {
                Space();
                if (Take() != c)
                    throw Text("Malformed JSON");
            }
            Text StringValue()
            {
                Need('"');
                Text out;
                while (At < TextIn.Length())
                {
                    char c = Take();
                    if (c == '"')
                        return out;
                    if ((unsigned char)c < 32)
                        throw Text("Control character in JSON string");
                    if (c != '\\')
                    {
                        out.Append(&c, 1);
                        continue;
                    }
                    c = Take();
                    if (c == '"' || c == '\\' || c == '/')
                        out.Append(&c, 1);
                    else if (c == 'n')
                        out.Append("\n");
                    else if (c == 'r')
                        out.Append("\r");
                    else if (c == 't')
                        out.Append("\t");
                    else if (c == 'b')
                        out.Append("\b");
                    else if (c == 'f')
                        out.Append("\f");
                    else if (c == 'u')
                    {
                        uint32_t value = 0;
                        for (int n = 0; n < 4; ++n)
                        {
                            char h = Take();
                            int x = h >= '0' && h <= '9'   ? h - '0'
                                    : h >= 'a' && h <= 'f' ? h - 'a' + 10
                                    : h >= 'A' && h <= 'F' ? h - 'A' + 10
                                                           : -1;
                            if (x < 0)
                                throw Text("Invalid Unicode escape");
                            value = (value << 4) | uint32_t(x);
                        }
                        if (value < 128)
                        {
                            char b = char(value);
                            out.Append(&b, 1);
                        }
                        else if (value < 2048)
                        {
                            char b[] = {char(0xc0 | (value >> 6)), char(0x80 | (value & 63))};
                            out.Append(b, 2);
                        }
                        else
                        {
                            char b[] = {char(0xe0 | (value >> 12)),
                                        char(0x80 | ((value >> 6) & 63)),
                                        char(0x80 | (value & 63))};
                            out.Append(b, 3);
                        }
                    }
                    else
                        throw Text("Invalid JSON escape");
                }
                throw Text("Unclosed JSON string");
            }
            Json Read(size_t depth = 0)
            {
                if (depth > 128)
                    throw Text("JSON nesting exceeds 128");
                Space();
                if (At >= TextIn.Length())
                    throw Text("Empty JSON");
                char c = TextIn[At];
                if (c == '"')
                    return Str(StringValue());
                if (c == '{' || c == '[')
                {
                    ++At;
                    Json j = c == '{' ? Obj() : Arr();
                    Space();
                    if (At < TextIn.Length() && TextIn[At] == (c == '{' ? '}' : ']'))
                    {
                        ++At;
                        return j;
                    }
                    for (;;)
                    {
                        Text key;
                        if (c == '{')
                        {
                            key = StringValue();
                            Need(':');
                            for (const auto& old : j.Keys)
                                if (old.Equals(key))
                                    throw Text("Duplicate JSON key: ") + key;
                            j.Keys.Add(key);
                        }
                        j.Items.Add(Read(depth + 1));
                        Space();
                        char end = Take();
                        if (end == (c == '{' ? '}' : ']'))
                            return j;
                        if (end != ',')
                            throw Text("Expected JSON comma");
                    }
                }
                size_t first = At;
                while (At < TextIn.Length() && TextIn[At] != ',' && TextIn[At] != ']' && TextIn[At] != '}' &&
                       (unsigned char)TextIn[At] > 32)
                    ++At;
                Text raw = TextIn.Substring(first, At - first);
                Json j;
                if (Eq(raw, "null"))
                    return j;
                if (Eq(raw, "true") || Eq(raw, "false"))
                {
                    j.Type = Boolean;
                    j.Value = raw;
                    return j;
                }
                char* end = nullptr;
                strtod(raw.CStr(), &end);
                if (raw.IsEmpty() || !end || *end)
                    throw Text("Invalid JSON value");
                j.Type = Number;
                j.Value = raw;
                return j;
            }
        };
        static Json Parse(const Text& text)
        {
            Reader reader{text};
            Json value = reader.Read();
            reader.Space();
            if (reader.At != text.Length())
                throw Text("Trailing JSON text");
            return value;
        }
    };
    inline size_t Find(const Json& values, const char* field, const Text& value)
    {
        for (size_t n = 0; n < values.Items.Count(); ++n)
            if (values.Items[n].S(field).Equals(value))
                return n;
        return SIZE_MAX;
    }
    inline Json Location(const Text& file, int64_t line = 0, int64_t column = 0)
    {
        Json j = Json::Obj();
        j["file"] = Json::Str(file);
        j["line"] = Json::Int(line);
        j["column"] = Json::Int(column);
        return j;
    }
} // namespace ReflectTool