#pragma once
#include "app/AppContext.h"
struct PaperTextureKey
{
    int width = 0, height = 0, color = 0, hAlign = 0, vAlign = 0;
    NoteStyle base{};
    std::wstring text;
    std::vector<NoteStyle> styles;
    std::vector<int> paragraphs;
    bool editing = false, selectionVisible = false;
    size_t first = 0, last = 0;
    std::wstring imageFile;
    unsigned imageResolution = 0;
    ImageGeometry::Transform imageTransform;
    bool imageEditing = false;
    bool imageBehindText = false;
    bool operator==(const PaperTextureKey &) const = default;
};
inline PaperRenderCache::TextureCache<PaperTextureKey, 8> g_textureCache;
inline bool g_renderCacheEnabled = true;

PaperTextureKey TextureKeyFor(Note &note);
PaperRenderCache::ShadowKey<PaperBending::ROWS> ShadowKeyFor(const Note &note, int canvas);
bool BuildPaperTexture(Note &note, HDC screenDC, std::vector<uint32_t> &out, bool &richOK);