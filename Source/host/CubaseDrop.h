#pragma once

// What Cubase hands over when something is dragged out of it (PLUGIN-PLAN 7.14, decisions 27 to 30). It can come as files or as
// text: a path, a file: address, Steinberg's Clipboard VST-XML (a description of one or more clips), or a "vstsound:" path, which
// names a sound inside Cubase's own locked library. One reader for all of it: plain functions that open no file.
//
// Nobody has shown us a real text from Cubase 11 yet. So the reader is generous: a value may stand in an element or in an
// attribute, at any depth, in any letter case, with or without the DTD, and text that is cut off still gives what came before
// the cut. What it cannot read it says exactly (Kind).

#include <juce_core/juce_core.h>

#include <cstdint>
#include <optional>
#include <string>
#include <utility>

namespace sl::host
{
    struct CubaseDrop
    {
        enum class Kind : std::uint8_t
        {
            unknown,   // none of the below: the Diagnostics page shows it
            file,      // path names a sound file (or whatever Cubase calls one: the caller looks whether it is there)
            locked,    // a sound inside Cubase's own library ("vstsound:"): there is no file to open
            noFile     // a clip that names no file
        };

        Kind kind = Kind::unknown;
        juce::String path;                  // file: the full path (or a bare name, when Cubase sent no more). locked: as it came
        juce::String name;                  // the clip's own name, when it has one
        bool isClip = false;                // it came as VST-XML, so start and end count; else the file loads as any file does
        std::optional<double> start, end;   // the piece of the file, in the numbers of the text (pieceOfFile)
        int clips = 1;                      // how many clips (or paths) the text named; this is the first
        bool joined = false;                // the clip joins several files; this is its first piece
    };

    /** Reads a text that was dropped. */
    CubaseDrop readDroppedText (const juce::String& text);

    /** A path into Cubase's own library, which arrives as a file drop or as text. */
    bool isLockedSound (const juce::String& path);

    /** The last part of a path, with either kind of slash. */
    juce::String fileNameOf (const juce::String& path);

    /** A whole path of this computer or of the network: juce::File can be made from it. */
    bool isWholePath (const juce::String& path);

    /** Frames [first, second) of a file of `frames` that start and end mean (decision 28). They are samples of the file. As
        seconds they are read when samples would make a piece shorter than 64, or when one of them is no whole number and only
        seconds fit. Up to 1 % past the end is cut to the end. Nothing: they are missing or do not fit, so the whole file counts. */
    std::optional<std::pair<std::int64_t, std::int64_t>> pieceOfFile (std::optional<double> start, std::optional<double> end,
                                                                     std::int64_t frames, double sampleRate);

    inline constexpr std::int64_t kShortestPiece = 64;

    /** The clip a file is loaded for: the Region becomes its piece. */
    struct ClipPiece
    {
        std::optional<double> start, end;
        std::string which;   // for the toast: "the first of 3 clips", or empty
    };

    ClipPiece clipPieceOf (const CubaseDrop& drop);
}
