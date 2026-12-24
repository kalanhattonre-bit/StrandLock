// The reader of what Cubase hands over when something is dragged out of it (PLUGIN-PLAN 7.14, decisions 27 to 30; host/CubaseDrop).
//   - cubaseDropTexts (doc): texts good, odd and broken: the right file and piece, or the right reason.
//   - cubaseDropPieces (doc): start and end as samples, as seconds, over the end, missing.
//   - cubaseDropNoise (doc): a megabyte of noise, cut texts and random bytes of a good one never hang and never name a wrong file.
//
// The texts are our own. Nobody has a real one from Cubase 11 yet: the first that Kalan sends belongs in here.

#include "host/CubaseDrop.h"
#include "support/Check.h"
#include "support/TestRegistry.h"

#include <chrono>
#include <cmath>
#include <optional>
#include <string>
#include <vector>

namespace
{
    using namespace sl;
    using namespace sl::test;
    using host::CubaseDrop;
    using Kind = host::CubaseDrop::Kind;

    juce::String utf8 (const std::string& s) { return juce::String::fromUTF8 (s.data(), (int) s.size()); }

    const char* nameOf (Kind k)
    {
        return k == Kind::file ? "file" : k == Kind::locked ? "locked" : k == Kind::noFile ? "no file" : "unknown";
    }

    struct Want
    {
        const char* what;
        std::string text;
        Kind kind;
        std::string path = {};
        std::optional<double> start = {}, end = {};
        int clips = 1;
        bool joined = false;
        std::string name = {};
    };

    bool same (std::optional<double> a, std::optional<double> b)
    {
        return a.has_value() == b.has_value() && (! a || std::abs (*a - *b) < 1.0e-9);
    }

    /** A clip as we expect one: elements. */
    std::string clip (const std::string& name, const std::string& file, const std::string& start, const std::string& end)
    {
        return "  <region id=\"r-" + name + "\">\r\n    <name>" + name + "</name>\r\n    <filename>" + file + "</filename>\r\n    <start>" + start
               + "</start>\r\n    <end>" + end + "</end>\r\n    <tempo>120.0</tempo>\r\n    <rootkey>60</rootkey>\r\n    <color>#ff8000</color>\r\n  </region>\r\n";
    }

    std::string sheet (const std::string& inside, const std::string& before = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\r\n")
    {
        return before + "<vst-xml version=\"1.0\">\r\n  <sourceApp><name>Some Host</name><version>11.0.41</version></sourceApp>\r\n" + inside + "</vst-xml>\r\n";
    }

    std::vector<Want> texts()
    {
        const std::string take = "C:\\Projects\\Night\\Audio\\Take 01.wav", library = "vstsound:\\\\0123456789ABCDEF0123456789ABCDEF\\Audio Files\\Some Set\\Loops\\Pad_90.wav";
        return {
            // good ones
            { "a clip of a session", sheet (clip ("Take 01", take, "44100", "132300")), Kind::file, take, 44100.0, 132300.0, 1, false, "Take 01" },
            { "without the first line", sheet (clip ("Take 01", take, "0", "100"), ""), Kind::file, take, 0.0, 100.0 },
            { "with a DTD's address", sheet (clip ("a", take, "1", "2000"), "<?xml version='1.0'?><!DOCTYPE vst-xml SYSTEM \"some.dtd\">"), Kind::file, take, 1.0, 2000.0 },
            { "with a DTD inside", sheet (clip ("a", take, "1", "2000"), "<!DOCTYPE vst-xml [ <!ELEMENT region (name,filename)> <!ENTITY x \"y\"> ]>\n"), Kind::file, take, 1.0, 2000.0 },
            { "all in attributes", "<vst-xml><region name=\"Take 01\" filename=\"" + take + "\" start=\"500\" end=\"90500\"/></vst-xml>", Kind::file, take, 500.0, 90500.0, 1, false, "Take 01" },
            { "attributes in single quotes, with spaces round the =", "<VST-XML><Region FileName = '" + take + "' Start = '500' END='90500' /></VST-XML>", Kind::file, take, 500.0, 90500.0 },
            { "all in capitals", "<VST-XML><REGION><FILENAME>" + take + "</FILENAME><START>7</START><END>7007</END></REGION></VST-XML>", Kind::file, take, 7.0, 7007.0 },
            { "deeper than expected", "<vst-xml><track><events><region><audio><filename>" + take + "</filename><range><start>10</start><end>5010</end></range></audio></region></events></track></vst-xml>",
              Kind::file, take, 10.0, 5010.0 },
            { "with a prefix", "<s:vst-xml xmlns:s=\"urn:x\"><s:region><s:filename>" + take + "</s:filename></s:region></s:vst-xml>", Kind::file, take },
            { "umlauts", sheet (clip ("M\xc3\xa4rz", "D:\\M\xc3\xbcsik\\Gr\xc3\xbc\xc3\x9f" "e\\M\xc3\xa4rz.wav", "0", "48000")), Kind::file, "D:\\M\xc3\xbcsik\\Gr\xc3\xbc\xc3\x9f" "e\\M\xc3\xa4rz.wav", 0.0, 48000.0, 1, false, "M\xc3\xa4rz" },
            { "umlauts as numbers", sheet (clip ("a", "D:\\M&#252;sik\\M&#xE4;rz.wav", "0", "48000")), Kind::file, "D:\\M\xc3\xbcsik\\M\xc3\xa4rz.wav", 0.0, 48000.0 },
            { "&amp; and &apos;", sheet (clip ("Drum &amp; Bass", "C:\\Drum &amp; Bass\\it&apos;s.wav", "0", "9000")), Kind::file, "C:\\Drum & Bass\\it's.wav", 0.0, 9000.0, 1, false, "Drum & Bass" },
            { "a bare & that should have been &amp;", sheet (clip ("a", "C:\\Drum & Bass\\R&B;.wav", "0", "9000")), Kind::file, "C:\\Drum & Bass\\R&B;.wav", 0.0, 9000.0 },
            { "a network path", sheet (clip ("a", "\\\\STUDIO-PC\\Samples\\Hits\\one.wav", "0", "9000")), Kind::file, "\\\\STUDIO-PC\\Samples\\Hits\\one.wav", 0.0, 9000.0 },
            { "an address in the XML", sheet (clip ("a", "file:///C:/My%20Loops/a%26b.wav", "0", "9000")), Kind::file, "C:\\My Loops\\a&b.wav", 0.0, 9000.0 },
            { "CDATA and a comment", "<vst-xml><!-- <region><filename>C:\\no.wav</filename></region> --><region><filename><![CDATA[C:\\a<b>\\R&D.wav]]></filename></region></vst-xml>", Kind::file, "C:\\a<b>\\R&D.wav" },
            { "a loop's start and end are not the clip's", "<vst-xml><region><name>a</name><filename>" + take + "</filename><loop><start>5</start><end>6</end></loop><start>1000</start><end>9000</end></region></vst-xml>",
              Kind::file, take, 1000.0, 9000.0 },
            { "a length in place of the end", "<vst-xml><region filename=\"" + take + "\"><start>1000</start><length>4000</length></region></vst-xml>", Kind::file, take, 1000.0, 5000.0 },
            { "no start and end", "<vst-xml><region><filename>" + take + "</filename></region></vst-xml>", Kind::file, take },
            { "seconds with a comma", sheet (clip ("a", take, "1,5", "2,25")), Kind::file, take, 1.5, 2.25 },
            { "two clips: the first", sheet (clip ("one", take, "10", "1010") + clip ("two", "C:\\two.wav", "20", "2020")), Kind::file, take, 10.0, 1010.0, 2, false, "one" },
            { "three clips, one of them silence", sheet ("<region type=\"silence\"><name>gap</name><start>0</start><end>9</end></region>" + clip ("one", take, "10", "1010") + clip ("two", "C:\\two.wav", "20", "2020")),
              Kind::file, take, 10.0, 1010.0, 2 },
            { "a joined clip: its first piece", sheet ("<region id=\"j\" type=\"join\"><name>Glue</name><start>0</start><end>50000</end><segment><filename>" + take
                + "</filename><start>0</start><length>20000</length><fileOffset>3000</fileOffset></segment><segment><filename>C:\\two.wav</filename><start>20000</start><length>30000</length></segment></region>"),
              Kind::file, take, 3000.0, 23000.0, 1, true, "Glue" },
            { "a joined clip in attributes", "<vst-xml><region type='join'><segment filename='" + take + "' start='5' length='700'/><segment filename='C:\\b.wav' start='705' length='700'/></region></vst-xml>",
              Kind::file, take, 5.0, 705.0, 1, true },
            // locked ones
            { "a library sound alone", library, Kind::locked, library },
            { "a library sound in other letters", "VSTSound:\\\\00\\a.wav\r\n", Kind::locked, "VSTSound:\\\\00\\a.wav" },
            { "a library sound in the XML", sheet (clip ("Pad", library, "0", "90000")), Kind::locked, library, 0.0, 90000.0 },
            // plain ones
            { "a path", take, Kind::file, take },
            { "a path in quotes, with a line end", "  \"" + take + "\" \r\n", Kind::file, take },
            { "a path with the other slashes", "C:/Loops/a b.wav", Kind::file, "C:\\Loops\\a b.wav" },
            { "a path with a % in it", "C:\\Loops\\100%25.wav", Kind::file, "C:\\Loops\\100%25.wav" },
            { "a file: address", "file:///C:/My%20Loops/M%C3%A4rz%20+%201.wav", Kind::file, "C:\\My Loops\\M\xc3\xa4rz + 1.wav" },
            { "a file: address of this computer", "FILE://localhost/C:/Loops/a.wav", Kind::file, "C:\\Loops\\a.wav" },
            { "a file: address of a server", "file://NAS01/Loops/Kick%20Drum.wav", Kind::file, "\\\\NAS01\\Loops\\Kick Drum.wav" },
            { "three paths: the first", "C:\\a.wav\r\nC:\\b.wav\r\nC:\\c.wav", Kind::file, "C:\\a.wav", {}, {}, 3 },
            { "a byte order mark before it", "\xef\xbb\xbf" + take, Kind::file, take },
            // clips without a file
            { "a clip without a file", sheet ("<region><name>Part 1</name><start>0</start><end>9</end></region>"), Kind::noFile, "", {}, {}, 1, false, "Part 1" },
            { "an empty file name", sheet (clip ("a", "  ", "0", "9")), Kind::noFile },
            { "a sheet with nothing in it", "<vst-xml version=\"1.0\"></vst-xml>", Kind::noFile },
            // broken ones
            { "cut in the second clip", (sheet (clip ("one", take, "10", "1010")) + "").substr (0, sheet (clip ("one", take, "10", "1010")).size() - 12) + "<region><name>tw", Kind::file, take, 10.0, 1010.0 },
            { "cut in the end's number: no end", "<vst-xml><region><filename>" + take + "</filename><start>10</start><end>90", Kind::file, take, 10.0, {} },
            { "a quote that never closes", "<vst-xml><region name=\"a><filename>" + take + "</filename></region></vst-xml>", Kind::file, take },
            { "ends that have no beginning", "<vst-xml></b></region><region></i><filename>" + take + "</filename></start></region></vst-xml>", Kind::file, take },
            { "words for numbers", sheet (clip ("a", take, "the start", "12:30:01")), Kind::file, take },
            // nobody's
            { "nothing", "", Kind::unknown },
            { "words", "Audio 01, Event 3", Kind::unknown },
            { "a web page", "<html><body><a href=\"https://example.com/a.wav\">a sound</a></body></html>", Kind::unknown },
            { "a web address", "https://example.com/a.wav", Kind::unknown },
            { "a name without a folder", "Take 01.wav", Kind::unknown },
            { "a sum", "if a < b and c > d then", Kind::unknown },
        };
    }
}

SL_TEST ("doc", cubaseDropTexts)
{
    section ("Drops: what Cubase hands over as text gives the right file and piece, or the right reason (7.14 decisions 27 to 30)");

    const auto all = texts();
    int right = 0;
    for (const auto& t : all)
    {
        const auto d = host::readDroppedText (utf8 (t.text));
        const bool ok = d.kind == t.kind && d.path == utf8 (t.path) && same (d.start, t.start) && same (d.end, t.end) && d.clips == t.clips && d.joined == t.joined
                        && (t.name.empty() || d.name == utf8 (t.name));
        right += ok ? 1 : 0;
        if (! ok)
            note (fmt ("%s: %s \"%s\" %.2f to %.2f, %d clips, joined %d, name \"%s\"; expected %s \"%s\" %.2f to %.2f, %d", t.what, nameOf (d.kind), d.path.toRawUTF8(),
                       d.start.value_or (-1.0), d.end.value_or (-1.0), d.clips, (int) d.joined, d.name.toRawUTF8(), nameOf (t.kind), t.path.c_str(), t.start.value_or (-1.0),
                       t.end.value_or (-1.0), t.clips));
    }
    check (all.size() >= 45 && right == (int) all.size(), fmt ("%d of %d texts are read as they should be", right, (int) all.size()));

    // a joined clip whose name says so to the person, and several clips
    const auto two = host::clipPieceOf (host::readDroppedText (utf8 (sheet (clip ("a", "C:\\a.wav", "0", "99") + clip ("b", "C:\\b.wav", "0", "99") + clip ("c", "C:\\c.wav", "0", "99")))));
    check (two.which == "the first of 3 clips", fmt ("three clips: \"Loaded %s.\"", two.which.c_str()));
    check (host::isLockedSound ("vstsound:\\\\0\\a.wav") && host::isLockedSound (" VSTSOUND:x") && ! host::isLockedSound ("C:\\vstsound\\a.wav"), "a library sound that arrives as a file is known by its first word");
    check (host::fileNameOf ("C:\\a\\b.wav") == "b.wav" && host::fileNameOf ("/a/b.wav") == "b.wav" && host::fileNameOf ("b.wav") == "b.wav", "the name of a file is what stands after the last slash");
}

SL_TEST ("doc", cubaseDropPieces)
{
    section ("Drops: a clip's start and end as frames of the file: samples, else seconds, else the whole file (7.14 decision 28)");

    struct Row
    {
        const char* what;
        std::optional<double> start, end;
        std::int64_t frames;
        double rate;
        std::int64_t from, to;   // -1: the whole file
    };
    const Row rows[] = {
        { "samples", 44100.0, 132300.0, 441000, 44100.0, 44100, 132300 },
        { "samples at 96 kHz (the file's own, not the project's)", 96000.0, 192000.0, 960000, 96000.0, 96000, 192000 },
        { "the whole file as samples", 0.0, 441000.0, 441000, 44100.0, 0, 441000 },
        { "seconds: as samples it would be 2 long", 2.0, 4.0, 441000, 44100.0, 88200, 176400 },
        { "seconds with a fraction", 0.5, 1.25, 480000, 48000.0, 24000, 60000 },
        { "seconds with a fraction, more than 64 apart", 100.5, 200.25, 14400000, 48000.0, 4824000, 9612000 },
        { "samples with a fraction", 44100.25, 88200.75, 441000, 44100.0, 44100, 88201 },
        { "exactly 64 samples", 1000.0, 1064.0, 441000, 44100.0, 1000, 1064 },
        { "1 % over the end is cut", 1000.0, 445000.0, 441000, 44100.0, 1000, 441000 },
        { "a little before the start is cut", -20.0, 5000.0, 441000, 44100.0, 0, 5000 },
        { "2 % over the end does not fit", 1000.0, 450000.0, 441000, 44100.0, -1, -1 },
        { "an end before its start", 5000.0, 1000.0, 441000, 44100.0, -1, -1 },
        { "an end and a start that are one", 5000.0, 5000.0, 441000, 44100.0, -1, -1 },
        { "no end", 1000.0, std::nullopt, 441000, 44100.0, -1, -1 },
        { "no start", std::nullopt, 1000.0, 441000, 44100.0, -1, -1 },
        { "not a number", std::nan (""), 1000.0, 441000, 44100.0, -1, -1 },
    };
    int right = 0, count = 0;
    for (const auto& r : rows)
    {
        ++count;
        const auto p = host::pieceOfFile (r.start, r.end, r.frames, r.rate);
        const bool ok = r.from < 0 ? ! p.has_value() : p.has_value() && p->first == r.from && p->second == r.to;
        right += ok ? 1 : 0;
        if (! ok)
            note (fmt ("%s: %lld to %lld", r.what, p ? (long long) p->first : -1LL, p ? (long long) p->second : -1LL));
    }
    check (right == count, fmt ("%d of %d pieces are right", right, count));
}

SL_TEST ("doc", cubaseDropNoise)
{
    section ("Drops: a megabyte of noise, a good text cut at every place, and one with any byte changed");

    const auto good = sheet (clip ("Take 01", "C:\\Audio\\Take 01.wav", "44100", "132300"));
    const auto t0 = std::chrono::steady_clock::now();
    std::string noise;
    std::uint32_t seed = 7;
    const char letters[] = "<>\"'&;/=abcdefgh <region <a b='&#x; ]]>--!?\n0123456789C:\\";
    while (noise.size() < 1024 * 1024)
    {
        seed = seed * 1664525u + 1013904223u;
        noise += letters[(seed >> 16) % (sizeof (letters) - 1)];
    }
    const auto alone = host::readDroppedText (utf8 (noise));
    const auto before = host::readDroppedText (utf8 (noise + good)), after = host::readDroppedText (utf8 (good + noise));
    const double ms = std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - t0).count();
    check (alone.kind != Kind::locked && ms < 20000.0, fmt ("three texts of a megabyte are read in %.0f ms", ms));
    check (before.kind == Kind::file && before.path == "C:\\Audio\\Take 01.wav" && same (before.end, 132300.0) && after.kind == Kind::file && after.path == before.path && same (after.start, 44100.0),
           "the clip in it is found, with the noise before it or after it");

    int cuts = 0, wrong = 0, whole = 0;
    for (std::size_t n = 0; n <= good.size(); ++n)
    {
        ++cuts;
        const auto d = host::readDroppedText (utf8 (good.substr (0, n)));
        if (d.kind == Kind::file)
        {
            whole += d.path == "C:\\Audio\\Take 01.wav" ? 1 : 0;
            wrong += d.path != "C:\\Audio\\Take 01.wav" || (d.start && ! same (d.start, 44100.0)) || (d.end && ! same (d.end, 132300.0)) ? 1 : 0;
        }
    }
    check (cuts > 300 && wrong == 0 && whole > 50, fmt ("cut at each of %d places: %d times the file is read, %d times a wrong file or number", cuts, whole, wrong));

    int kept = 0, changed = 0;
    for (std::size_t n = 0; n < good.size(); ++n)
    {
        auto odd = good;
        odd[n] = odd[n] == '#' ? '<' : '#';
        ++changed;
        kept += host::readDroppedText (utf8 (odd)).kind != Kind::unknown ? 1 : 0;
    }
    check (kept >= changed * 9 / 10, fmt ("one byte changed at each of %d places: %d are still known as a clip", changed, kept));
}
