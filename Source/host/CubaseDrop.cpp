#include "CubaseDrop.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace sl::host
{
    namespace
    {
        // The text is read as UTF-8 bytes, once from front to back, so a megabyte of anything takes no time.

        char lower (char c) noexcept { return c >= 'A' && c <= 'Z' ? (char) (c - 'A' + 'a') : c; }
        bool isSpace (char c) noexcept { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }
        bool isSlash (char c) noexcept { return c == '\\' || c == '/'; }
        bool isLetter (char c) noexcept { return lower (c) >= 'a' && lower (c) <= 'z'; }

        std::string lowered (std::string s)
        {
            std::transform (s.begin(), s.end(), s.begin(), lower);
            return s;
        }

        /** s begins with word (given in small letters) in any letter case. */
        bool beginsWith (const std::string& s, const char* word)
        {
            std::size_t i = 0;
            for (; word[i] != 0; ++i)
                if (i >= s.size() || lower (s[i]) != word[i])
                    return false;
            return true;
        }

        std::string trimmed (const std::string& s)
        {
            std::size_t a = 0, b = s.size();
            while (a < b && isSpace (s[a]))
                ++a;
            while (b > a && isSpace (s[b - 1]))
                --b;
            return s.substr (a, b - a);
        }

        /** Without the quotes around it. */
        std::string unquoted (const std::string& s)
        {
            const auto t = trimmed (s);
            if (t.size() >= 2 && (t.front() == '"' || t.front() == '\'') && t.back() == t.front())
                return trimmed (t.substr (1, t.size() - 2));
            return t;
        }

        int hexDigit (char c) noexcept
        {
            c = lower (c);
            return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
        }

        void appendUtf8 (std::string& out, std::uint32_t c)
        {
            if (c == 0 || c > 0x10ffff || (c >= 0xd800 && c <= 0xdfff))
                return;
            if (c < 0x80)
            {
                out += (char) c;
            }
            else if (c < 0x800)
            {
                out += (char) (0xc0 | (c >> 6));
                out += (char) (0x80 | (c & 0x3f));
            }
            else if (c < 0x10000)
            {
                out += (char) (0xe0 | (c >> 12));
                out += (char) (0x80 | ((c >> 6) & 0x3f));
                out += (char) (0x80 | (c & 0x3f));
            }
            else
            {
                out += (char) (0xf0 | (c >> 18));
                out += (char) (0x80 | ((c >> 12) & 0x3f));
                out += (char) (0x80 | ((c >> 6) & 0x3f));
                out += (char) (0x80 | (c & 0x3f));
            }
        }

        /** &amp; &lt; &gt; &quot; &apos; &#228; and &#xE4; as the characters they stand for; any other & stays. */
        std::string withoutEntities (const std::string& s)
        {
            if (s.find ('&') == std::string::npos)
                return s;
            std::string out;
            out.reserve (s.size());
            for (std::size_t i = 0; i < s.size(); ++i)
            {
                auto semi = i;   // the ; of a short word right after the &
                if (s[i] == '&')
                    while (semi < s.size() && semi - i <= 10 && s[semi] != ';')
                        ++semi;
                if (s[i] != '&' || semi >= s.size() || s[semi] != ';')
                {
                    out += s[i];
                    continue;
                }
                const auto word = lowered (s.substr (i + 1, semi - i - 1));
                if (word == "amp")
                    out += '&';
                else if (word == "lt")
                    out += '<';
                else if (word == "gt")
                    out += '>';
                else if (word == "quot")
                    out += '"';
                else if (word == "apos")
                    out += '\'';
                else if (word.size() > 1 && word[0] == '#')
                {
                    const bool hex = word[1] == 'x';
                    std::uint32_t c = 0;
                    bool good = word.size() > (hex ? 2u : 1u);
                    for (std::size_t k = hex ? 2 : 1; k < word.size(); ++k)
                    {
                        const int d = hexDigit (word[k]);
                        good = good && d >= 0 && (hex || d < 10);
                        c = c * (hex ? 16u : 10u) + (std::uint32_t) std::max (0, d);
                    }
                    if (! good)
                    {
                        out += s[i];
                        continue;
                    }
                    appendUtf8 (out, c);
                }
                else
                {
                    out += s[i];
                    continue;
                }
                i = semi;
            }
            return out;
        }

        /** %20 and the like as their bytes (a + stays a +); a % that begins no pair of hex digits stays. */
        std::string withoutPercents (const std::string& s)
        {
            std::string out;
            out.reserve (s.size());
            for (std::size_t i = 0; i < s.size(); ++i)
            {
                const int a = s[i] == '%' && i + 2 < s.size() ? hexDigit (s[i + 1]) : -1;
                const int b = a >= 0 ? hexDigit (s[i + 2]) : -1;
                if (b >= 0 && (a != 0 || b != 0))
                {
                    out += (char) (a * 16 + b);
                    i += 2;
                }
                else
                {
                    out += s[i];
                }
            }
            return out;
        }

        bool isDrivePath (const std::string& s)
        {
            return s.size() >= 3 && isLetter (s[0]) && s[1] == ':' && isSlash (s[2]);
        }

        bool isNetworkPath (const std::string& s)
        {
            return s.size() >= 3 && isSlash (s[0]) && s[1] == s[0] && ! isSlash (s[2]);
        }

        /** Windows' own slashes in a Windows path. */
        std::string tidy (std::string s)
        {
            if (isDrivePath (s) || (s.size() > 2 && s[0] == '\\' && s[1] == '\\'))
                std::replace (s.begin(), s.end(), '/', '\\');
           #if JUCE_WINDOWS
            else if (isNetworkPath (s))
                std::replace (s.begin(), s.end(), '/', '\\');
           #endif
            return s;
        }

        /** A file: address as a path: file:///C:/My%20Loops/a.wav, file://server/share/a.wav, file:/C:/a.wav. */
        std::string pathOfAddress (const std::string& address)
        {
            auto s = withoutPercents (address.substr (5));   // after "file:"
            if (beginsWith (s, "//localhost/") || beginsWith (s, "\\\\localhost\\"))
                s = s.substr (11);
            std::size_t slashes = 0;
            while (slashes < s.size() && isSlash (s[slashes]))
                ++slashes;
            const auto rest = s.substr (slashes);
            if (isDrivePath (rest))
                return tidy (rest);
            if (slashes == 2 || slashes > 3)
                return tidy ("\\\\" + rest);   // a server
            return slashes == 0 ? rest : "/" + rest;
        }

        /** What a text names, when it is a path: a file: address resolved, the quotes gone. */
        std::string pathOf (const std::string& text)
        {
            const auto s = unquoted (text);
            return beginsWith (s, "file:") ? pathOfAddress (s) : tidy (s);
        }

        bool isLocked (const std::string& path)
        {
            return beginsWith (path, "vstsound:");
        }

        /** Whether a line of plain text is a path: a whole one, with nothing in it that no path can have. */
        bool looksLikeAPath (const std::string& path)
        {
            if (path.size() > 32000 || std::any_of (path.begin(), path.end(), [] (char c) { return (unsigned char) c < 32 || c == '<' || c == '>' || c == '|' || c == '"'; }))
                return false;
            return isLocked (path) || isWholePath (juce::String::fromUTF8 (path.data(), (int) path.size()));
        }

        std::optional<double> numberOf (const std::string& text)
        {
            auto s = trimmed (text);
            std::replace (s.begin(), s.end(), ',', '.');
            if (s.empty() || s.size() > 60 || s.find_first_not_of ("0123456789.+-eE") != std::string::npos || s.find_first_of ("0123456789") == std::string::npos
                || std::count (s.begin(), s.end(), '.') > 1)
                return std::nullopt;
            const double v = juce::String (s).getDoubleValue();
            if (! std::isfinite (v))
                return std::nullopt;
            return v;
        }

        //==========================================================================================
        // The XML.

        /** The values a region (or one of the pieces of a clip that joins files) names. */
        struct Named
        {
            std::string name, file;
            std::optional<double> start, end, length, offset;

            /** Takes a value by its name; the first one of a kind counts. */
            void take (const std::string& what, const std::string& value)
            {
                const auto text = [&value] (std::string& to)
                {
                    if (to.empty())
                        to = trimmed (value);
                };
                const auto number = [&value] (std::optional<double>& to)
                {
                    if (! to)
                        to = numberOf (value);
                };
                if (what == "name")
                    text (name);
                else if (what == "filename" || what == "file" || what == "path" || what == "filepath" || what == "url" || what == "uri" || what == "href"
                         || what == "src")
                    text (file);
                else if (what == "start")
                    number (start);
                else if (what == "end")
                    number (end);
                else if (what == "length")
                    number (length);
                else if (what == "fileoffset" || what == "offset")
                    number (offset);
            }
        };

        struct Region
        {
            Named own;
            std::vector<Named> segments;
            bool joins = false;
        };

        /** The end of a tag's own name, without a prefix ("ns:region" is a region), in small letters. */
        std::string localName (const std::string& name)
        {
            const auto colon = name.rfind (':');
            return lowered (colon == std::string::npos ? name : name.substr (colon + 1));
        }

        /** Elements whose own start and end say something else than the piece of the file. */
        bool hidesNumbers (const std::string& element)
        {
            return element == "loop" || element == "projecttime" || element == "signature" || element == "tempo" || element == "color"
                   || element == "sourceapp" || element == "fade" || element == "fadein" || element == "fadeout" || element == "marker";
        }

        struct Reader
        {
            std::vector<Region> regions;
            Region loose;                      // values outside every region: a text with other names for its elements
            std::vector<std::string> open;     // the elements the reader is in
            bool sawRegion = false;

            int depthOf (const char* element) const
            {
                return (int) std::count (open.begin(), open.end(), element);
            }

            void value (const std::string& what, const std::string& text)
            {
                if (std::any_of (open.begin(), open.end(), hidesNumbers))
                    return;
                auto& region = depthOf ("region") > 0 && ! regions.empty() ? regions.back() : loose;
                if (depthOf ("segment") > 0 && ! region.segments.empty())
                    region.segments.back().take (what, text);
                else
                    region.own.take (what, text);
            }

            void begin (const std::string& element)
            {
                if (element == "region")
                {
                    sawRegion = true;
                    regions.emplace_back();
                }
                else if (element == "segment")
                {
                    (depthOf ("region") > 0 && ! regions.empty() ? regions.back() : loose).segments.emplace_back();
                }
                open.push_back (element);
            }

            void finish (const std::string& element)
            {
                // an end with no beginning is skipped; one that was forgotten inside ends with it
                const auto found = std::find (open.rbegin(), open.rend(), element);
                if (found != open.rend())
                    open.erase (found.base() - 1, open.end());
            }
        };

        /** The attributes of a tag: name="value", name='value' or name=value. */
        void readAttributes (const std::string& s, std::size_t at, std::size_t to, Reader& reader, bool isRegion)
        {
            while (at < to)
            {
                while (at < to && (isSpace (s[at]) || s[at] == '/'))
                    ++at;
                const auto from = at;
                while (at < to && ! isSpace (s[at]) && s[at] != '=')
                    ++at;
                const auto name = localName (s.substr (from, at - from));
                while (at < to && isSpace (s[at]))
                    ++at;
                if (at >= to || s[at] != '=')
                {
                    if (at == from)
                        ++at;
                    continue;
                }
                ++at;
                while (at < to && isSpace (s[at]))
                    ++at;
                std::size_t begin = at, end = at;
                if (at < to && (s[at] == '"' || s[at] == '\''))
                {
                    begin = at + 1;
                    end = std::min (to, s.find (s[at], begin));
                    at = end + 1;
                }
                else
                {
                    while (at < to && ! isSpace (s[at]))
                        ++at;
                    end = at;
                }
                const auto value = withoutEntities (s.substr (begin, end - begin));
                if (isRegion && name == "type" && ! reader.regions.empty())
                    reader.regions.back().joins = lowered (trimmed (value)) == "join";
                else
                    reader.value (name, value);
            }
        }

        /** The end of the tag that begins at `from`, or the text's end. A > inside quotes does not count, unless the quotes never
            close. */
        std::size_t endOfTag (const std::string& s, std::size_t from)
        {
            constexpr std::size_t kLongestValue = 10000;
            char quote = 0;
            std::size_t opened = from;
            for (std::size_t i = from; i < s.size(); ++i)
            {
                if (quote != 0)
                {
                    if (s[i] == quote)
                        quote = 0;
                    else if (i - opened > kLongestValue)
                        break;
                }
                else if (s[i] == '"' || s[i] == '\'')
                {
                    quote = s[i];
                    opened = i;
                }
                else if (s[i] == '>')
                {
                    return i;
                }
            }
            return std::min (s.size(), s.find ('>', opened));
        }

        /** The end of <!DOCTYPE ... >: its DTD may stand inside it, in square brackets. */
        std::size_t endOfDoctype (const std::string& s, std::size_t from)
        {
            const auto bracket = s.find ('[', from), close = s.find ('>', from);
            if (bracket == std::string::npos || close == std::string::npos || close < bracket)
                return std::min (s.size(), close);
            const auto end = s.find (']', bracket);
            return end == std::string::npos ? s.size() : std::min (s.size(), s.find ('>', end));
        }

        Reader readXml (const std::string& s)
        {
            Reader reader;
            std::size_t at = 0;
            const auto text = [&reader] (const std::string& t)
            {
                if (! reader.open.empty() && ! trimmed (t).empty())
                {
                    const auto element = reader.open.back();
                    reader.value (element, t);
                }
            };
            while (at < s.size())
            {
                auto tag = s.find ('<', at);
                while (tag != std::string::npos && ! (tag + 1 < s.size() && (isLetter (s[tag + 1]) || s[tag + 1] == '/' || s[tag + 1] == '!' || s[tag + 1] == '?' || s[tag + 1] == '_')))
                    tag = s.find ('<', tag + 1);   // a < that begins no tag
                if (tag == std::string::npos)
                    break;                         // what is cut off does not count: a number might miss its end
                if (tag > at)
                    text (withoutEntities (s.substr (at, tag - at)));
                if (s.compare (tag, 4, "<!--") == 0)
                {
                    const auto end = s.find ("-->", tag + 4);
                    at = end == std::string::npos ? s.size() : end + 3;
                }
                else if (s.compare (tag, 9, "<![CDATA[") == 0)
                {
                    const auto end = std::min (s.size(), s.find ("]]>", tag + 9));
                    text (s.substr (tag + 9, end - tag - 9));
                    at = std::min (s.size(), end + 3);
                }
                else if (tag + 1 < s.size() && s[tag + 1] == '!')
                {
                    at = std::min (s.size(), endOfDoctype (s, tag) + 1);
                }
                else if (tag + 1 < s.size() && s[tag + 1] == '?')
                {
                    const auto end = s.find ("?>", tag);
                    at = end == std::string::npos ? s.size() : end + 2;
                }
                else
                {
                    const auto end = endOfTag (s, tag);
                    const bool closes = tag + 1 < end && s[tag + 1] == '/';
                    const auto from = tag + (closes ? 2 : 1);
                    auto to = from;
                    while (to < end && ! isSpace (s[to]) && s[to] != '/')
                        ++to;
                    const auto element = localName (s.substr (from, to - from));
                    if (closes)
                    {
                        reader.finish (element);
                    }
                    else if (! element.empty() && reader.open.size() < 40)
                    {
                        reader.begin (element);
                        readAttributes (s, to, end, reader, element == "region");
                        if (end > tag && end <= s.size() && s[end - 1] == '/')
                            reader.finish (element);
                    }
                    at = end + 1;
                }
            }
            return reader;
        }

        /** The file a region begins with, and the piece of it. */
        CubaseDrop dropOf (const Region& region)
        {
            CubaseDrop d;
            const Named* from = &region.own;
            const auto withFile = std::find_if (region.segments.begin(), region.segments.end(), [] (const Named& n) { return ! n.file.empty(); });
            const auto files = std::count_if (region.segments.begin(), region.segments.end(), [] (const Named& n) { return ! n.file.empty(); });
            const bool first = withFile != region.segments.end() && (region.own.file.empty() || region.joins);
            if (first)
                from = &*withFile;
            d.joined = first && files > 1;
            const auto path = pathOf (from->file);
            d.kind = path.empty() ? CubaseDrop::Kind::noFile : isLocked (path) ? CubaseDrop::Kind::locked : CubaseDrop::Kind::file;
            d.path = juce::String::fromUTF8 (path.data(), (int) path.size());
            const auto& name = region.own.name.empty() ? from->name : region.own.name;
            d.name = juce::String::fromUTF8 (name.data(), (int) name.size());
            d.isClip = true;
            // A piece of a joined clip says where in its file it begins (fileOffset); its start is its place in the clip.
            d.start = (first && from->offset) || ! from->start ? from->offset : from->start;
            d.end = first ? std::nullopt : from->end;
            if (! d.end && from->length)
            {
                d.start = d.start.value_or (0.0);
                d.end = *d.start + *from->length;
            }
            else if (first && ! d.end)
            {
                d.end = from->end;
            }
            return d;
        }

        CubaseDrop dropOf (const Reader& reader, bool isVstXml)
        {
            std::vector<const Region*> clips;
            for (const auto& r : reader.regions)
                if (! r.own.file.empty() || std::any_of (r.segments.begin(), r.segments.end(), [] (const Named& n) { return ! n.file.empty(); }))
                    clips.push_back (&r);
            if (! clips.empty())
            {
                auto d = dropOf (*clips.front());
                d.clips = (int) clips.size();
                return d;
            }
            if (! reader.loose.own.file.empty() || ! reader.loose.segments.empty())
                if (auto d = dropOf (reader.loose); d.kind != CubaseDrop::Kind::noFile && (isVstXml || looksLikeAPath (d.path.toStdString())))
                    return d;   // (a web page's text has addresses too: those are nobody's sound)
            CubaseDrop d;
            if (reader.sawRegion || isVstXml)
            {
                d.kind = CubaseDrop::Kind::noFile;
                d.isClip = true;
                const auto named = std::find_if (reader.regions.begin(), reader.regions.end(), [] (const Region& r) { return ! r.own.name.empty(); });
                if (named != reader.regions.end())
                    d.name = juce::String::fromUTF8 (named->own.name.data(), (int) named->own.name.size());
            }
            return d;
        }
    }

    //==============================================================================================
    bool isLockedSound (const juce::String& path)
    {
        return path.trimStart().startsWithIgnoreCase ("vstsound:");
    }

    juce::String fileNameOf (const juce::String& path)
    {
        return path.substring (1 + juce::jmax (path.lastIndexOfChar ('/'), path.lastIndexOfChar ('\\')));
    }

    bool isWholePath (const juce::String& path)
    {
       #if JUCE_WINDOWS
        const auto s = path.toStdString();
        return isDrivePath (s) || isNetworkPath (s);
       #else
        // the tests run on Linux too, where a file's path begins with a slash; a Windows path is one there for the reader alone
        const auto s = path.toStdString();
        return isDrivePath (s) || isNetworkPath (s) || path.startsWithChar ('/');
       #endif
    }

    CubaseDrop readDroppedText (const juce::String& dropped)
    {
        auto s = dropped.toStdString();
        if (s.size() >= 3 && (unsigned char) s[0] == 0xef && (unsigned char) s[1] == 0xbb && (unsigned char) s[2] == 0xbf)
            s.erase (0, 3);   // a byte order mark

        if (s.find ('<') != std::string::npos)
        {
            const auto root = lowered (s).find ("<vst-xml");
            const bool isVstXml = root != std::string::npos;
            const auto d = dropOf (readXml (isVstXml ? s.substr (root) : s), isVstXml);
            if (d.kind != CubaseDrop::Kind::unknown)
                return d;
        }

        // Plain text: the first line that is a path, and how many are.
        CubaseDrop d;
        int found = 0;
        for (std::size_t at = 0; at < s.size();)
        {
            const auto end = std::min (s.size(), s.find_first_of ("\r\n", at));
            if (end > at && end - at <= 40000)
            {
                const auto path = pathOf (s.substr (at, end - at));
                if (! path.empty() && looksLikeAPath (path) && ++found == 1)
                {
                    d.kind = isLocked (path) ? CubaseDrop::Kind::locked : CubaseDrop::Kind::file;
                    d.path = juce::String::fromUTF8 (path.data(), (int) path.size());
                }
            }
            at = end + 1;
        }
        d.clips = std::max (1, found);
        return d;
    }

    std::optional<std::pair<std::int64_t, std::int64_t>> pieceOfFile (std::optional<double> start, std::optional<double> end,
                                                                     std::int64_t frames, double sampleRate)
    {
        if (! start || ! end || ! std::isfinite (*start) || ! std::isfinite (*end) || frames < kShortestPiece)
            return std::nullopt;
        const auto n = (double) frames;
        const auto fit = [n] (double a, double b) -> std::optional<std::pair<std::int64_t, std::int64_t>>
        {
            a = std::round (std::max (0.0, a));
            b = std::round (b);
            if (b > std::ceil (n * 1.01))
                return std::nullopt;
            b = std::min (b, n);
            if (b - a < (double) kShortestPiece)
                return std::nullopt;
            return std::make_pair ((std::int64_t) a, (std::int64_t) b);
        };
        const bool seconds = sampleRate > 0.0 && std::isfinite (sampleRate);
        const auto isWhole = [] (double v) { return std::abs (v - std::round (v)) < 1.0e-9; };
        if (*end - *start < (double) kShortestPiece || ! isWhole (*start) || ! isWhole (*end))
            if (seconds)
                if (const auto piece = fit (*start * sampleRate, *end * sampleRate))
                    return piece;
        return fit (*start, *end);
    }

    ClipPiece clipPieceOf (const CubaseDrop& drop)
    {
        ClipPiece p;
        p.start = drop.start;
        p.end = drop.end;
        if (drop.clips > 1)
            p.which = "the first of " + std::to_string (drop.clips) + " clips";
        else if (drop.joined)
            p.which = "the first piece of a clip that joins several files";
        return p;
    }
}
