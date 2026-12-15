#pragma once
#include "PartNames.h"
#include "../core/SpectralSolo.h"
#include <unordered_map>
#include <set>

// Song-specific corrections live above the scan. A slot is a stable box ID.
// Its pieces refer to scan cells, never to a mutable name or a live track ID.
class SongParts {
public:
    using Bounds=stage::SpectralSolo::Bounds;
    using Timing=std::shared_ptr<const stage::TimingSplit>;
    using Span=stage::SpectralSolo::Span;
    struct Piece { int key; Bounds bounds; stage::TimingChoice timing{}; Span span{}; bool assigned=false; };
    struct Group {
        juce::String alias;
        bool hidden=false;
        std::vector<Piece> pieces;
    };
    enum class Axis { frequency, pan };
    struct Cut { float low, mid, high; };
    explicit SongParts(PartNames& parts):raw(parts) { sync(); }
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
    double exampleTime(int i,double sampleRate) const;
    juce::String name(int i) const;
    juce::String label(int i) const;
    int duplicate(int i,const juce::String&) const;
    bool rename(int i,juce::String);
    bool hide(int i,bool);
    std::vector<int> owners(int detection) const;
    int recover(int detection);
    int addRegion(int region);
    bool merge(int from,int into,juce::String alias={});
    // A negative destination creates a new part just for this passage.
    int assign(int from,int into,Span range,double duration,juce::String newName={});
    enum class Status { regular, assigned, outside };
    Status status(int slot,double seconds) const;
    bool overlaps(int slot,Span range) const;
    bool crossesEdit(int slot,double before,double now) const;
    const std::vector<Piece>& pieces(int i) const { return groups.at(size_t(i)).pieces; }
    std::optional<Cut> cuts(int i,Axis) const;
    using Targets=std::array<stage::SpectralSolo::Target,2>;
    Targets previewSplit(int i,Axis,float threshold) const;
    int split(int i,Axis,float threshold);
    bool canSplitByTiming(int i) const;
    Targets previewTiming(int i,Timing) const;
    int splitByTiming(int i,Timing);
    bool canUndo() const { return !past.empty(); }
    bool canRedo() const { return !future.empty(); }
    bool undo();
    bool redo();
    juce::var save() const;
    bool restore(const juce::var&);

    stage::SpectralSolo::Target target(int i) const;
    stage::SpectralSolo::Target target(const std::set<int>& slots) const;
    std::optional<stage::Object> example(int i) const;
    // One strongest observation per scan result, before user corrections.
    using Measurements=std::vector<const stage::Object*>;
    std::optional<stage::Object> measure(int i,const Measurements&,float coverage,double seconds=-1,double clock=-1) const;
    float priority(int i,float level) const;

private:
    using Layout=std::vector<Group>;
    PartNames& raw;
    std::unordered_map<int,int> sources;
    Layout groups;
    std::vector<Layout> past,future;
    int lookup(int key) const;
    std::array<Group,2> partition(int,Axis,float) const;
    std::array<Group,2> timedGroups(int i,Timing) const;
    int keep(int i,std::array<Group,2>);
    void addTo(stage::SpectralSolo::Target&,const Group&) const;
    void checkpoint();
    static constexpr int historyLimit=32;
};

// Audition state is independent of the inspected row. Solo overrides mute
// on other rows until the last solo is released.
struct PartMonitor {
    std::set<int> solos,mutes;
    bool contains(int slot) const { return solos.contains(slot) || mutes.contains(slot); }
    bool dimmed(int slot) const { return solos.empty() ? mutes.contains(slot) : !solos.contains(slot); }
    bool empty() const { return solos.empty() && mutes.empty(); }
    void toggle(int slot,bool mute);
    void merged(int from,int into);
    void split(int first,int second);
    void prune(const SongParts&);
};
