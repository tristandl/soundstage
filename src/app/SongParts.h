#pragma once
#include "PartNames.h"
#include "../core/SpectralSolo.h"
#include <unordered_map>

// Song-specific corrections live above the scan. A slot is a stable box ID.
// Its pieces refer to scan cells, never to a mutable name or a live track ID.
class SongParts {
public:
    using Bounds=stage::SpectralSolo::Bounds;
    struct Piece { int key; Bounds bounds; };
    struct Group {
        juce::String alias;
        bool hidden=false;
        std::vector<Piece> pieces;
    };
    enum class Axis { frequency, pan };
    struct Cut { float low, mid, high; };
    explicit SongParts(const PartNames& parts):raw(parts) { sync(); }
    void sync();
    void reset();
    int size() const { return int(groups.size()); }
    int count() const;
    const PartNames& detections() const { return raw; }
    bool exists(int i) const { return source(i)>=0; }
    bool visible(int i) const { return exists(i) && !groups[size_t(i)].hidden; }
    bool named(int i) const { return exists(i) && groups[size_t(i)].alias.isNotEmpty(); }
    int source(int i) const;
    const stage::SongRegion* passage(int i) const;
    juce::String name(int i) const;
    juce::String label(int i) const;
    int duplicate(int i,const juce::String&) const;
    bool rename(int i,juce::String);
    bool hide(int i,bool);
    bool merge(int from,int into,juce::String alias={});
    std::optional<Cut> cuts(int i,Axis) const;
    int split(int i,Axis,float threshold);
    bool canUndo() const { return !past.empty(); }
    bool canRedo() const { return !future.empty(); }
    bool undo();
    bool redo();
    juce::var save() const;
    bool restore(const juce::var&);

    stage::SpectralSolo::Target target(int i) const;
    std::optional<stage::Object> example(int i) const;
    // One strongest observation per scan result, before user corrections.
    using Measurements=std::vector<const stage::Object*>;
    std::optional<stage::Object> measure(int i,const Measurements&,float coverage) const;
    float priority(int i,float level) const;

private:
    using Layout=std::vector<Group>;
    const PartNames& raw;
    std::unordered_map<int,int> sources;
    Layout groups;
    std::vector<Layout> past,future;
    int lookup(int key) const;
    void checkpoint();
    static constexpr int historyLimit=32;
};
