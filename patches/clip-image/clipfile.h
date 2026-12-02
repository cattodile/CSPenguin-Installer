// Pictures of Clip Studio Paint's .clip files: the small preview inside, or all layers put together in full size.
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

struct ClipFile {
    int width = 0, height = 0;                  // of the canvas
    std::vector<uint8_t> preview;               // the picture that Clip Studio itself saved, a PNG file
    int preview_width = 0, preview_height = 0;

    static std::unique_ptr<ClipFile> open(const std::string &path);     // nullptr: not such a file
    static std::unique_ptr<ClipFile> open(const void *data, size_t size);   // the data has to stay until it is closed
    // 8 bit R G B A, not premultiplied, `stride` bytes per line. false: something is missing
    // (`why` says what)
    bool render(uint8_t *out, size_t stride);
    // Some things are not in the file as points: text, vector lines, borders of comic frames. Wherever the picture looks
    // different from the preview (R G B A, in its size), it is filled in from there, enlarged. Returns the share that was.
    double complete(uint8_t *picture, size_t stride, const uint8_t *preview, size_t preview_stride) const;
    std::string why;

    ~ClipFile();
    struct Private;
    std::unique_ptr<Private> p;
    ClipFile();
};
