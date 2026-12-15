#include "SongParts.h"
#include <algorithm>
#include <cmath>
#include <numeric>

using namespace juce;

namespace {
using Bin=stage::Contribution;
using Bounds=SongParts::Bounds;
float levelChange(float fraction) { return 10*std::log10(std::max(1e-12f,fraction)); }
float position(const Bin& b,SongParts::Axis axis) {
    return axis==SongParts::Axis::frequency ? b.hz : b.pan;
}
float quantile(stage::Contributions& bins,SongParts::Axis axis,float q) {
    std::sort(bins.begin(),bins.end(),[=](auto& a,auto& b){return position(a,axis)<position(b,axis);});
    float total=0;
    for (auto& b:bins) total+=b.power;
    float remaining=total*q;
    for (auto& b:bins) if ((remaining-=b.power)<=0) return position(b,axis);
    return position(bins.back(),axis);
}
float powerIn(const stage::Object& o,Bounds bounds) {
    if (!o.bins) return 0;
    float sum=0;
    for (const auto& b:*o.bins) if (bounds.includes(b.hz,b.pan)) sum+=b.power;
    return sum;
}
}

void SongParts::reset() {
    groups.clear(); past.clear(); future.clear(); sync();
}
void SongParts::sync() {
    sources.clear();
    if (!raw.song()) return;
    std::set<int> present;
    for (const auto& g:groups) for (auto piece:g.pieces) present.insert(piece.key);
    raw.retainRegions(present);
    const bool fresh=groups.empty();
    if (fresh) groups.resize(size_t(raw.size()));
    for (int i=0;i<raw.size();++i) {
        auto* r=raw.passage(i);
        if (!r) continue;
        sources[r->key]=i;
        if (present.insert(r->key).second) {
            auto& g=fresh ? groups[size_t(i)] : groups.emplace_back();
            g.pieces.push_back({r->key,{}});
        }
    }
}
int SongParts::lookup(int key) const {
    const auto it=sources.find(key);
    return it==sources.end() ? -1 : it->second;
}
int SongParts::source(int i) const {
    if (i>=0 && i<size())
        for (auto piece:groups[size_t(i)].pieces)
            if (int base=lookup(piece.key);base>=0) return base;
    return -1;
}
int SongParts::count() const {
    int n=0;
    for (int i=0;i<size();++i) n+=visible(i);
    return n;
}
const stage::SongRegion* SongParts::passage(int i) const {
    if (!exists(i)) return nullptr;
    const stage::SongRegion* best=nullptr;
    float bestPower=-1;
    for (const auto& piece:groups[size_t(i)].pieces) {
        const auto* r=raw.passage(lookup(piece.key));
        if (!r) continue;
        const float power=powerIn(r->passage,piece.bounds);
        if (power>bestPower) {best=r; bestPower=power;}
    }
    return best;
}
String SongParts::name(int i) const {
    if (!exists(i)) return {};
    return named(i) ? groups[size_t(i)].alias : raw.name(source(i));
}
String SongParts::label(int i) const {
    return exists(i) && !named(i) ? raw.label(source(i)) : name(i);
}
int SongParts::duplicate(int i,const String& nameToCheck) const {
    for (int j=0;j<size();++j) if (i!=j && exists(j) && name(j).equalsIgnoreCase(nameToCheck.trim())) return j;
    return -1;
}
void SongParts::checkpoint() {
    if (past.size()>=historyLimit) past.erase(past.begin());
    past.push_back(groups); future.clear();
}
bool SongParts::undo() {
    if (!canUndo()) return false;
    future.push_back(std::move(groups));
    groups=std::move(past.back()); past.pop_back(); sync();
    return true;
}
bool SongParts::redo() {
    if (!canRedo()) return false;
    past.push_back(std::move(groups));
    groups=std::move(future.back()); future.pop_back(); sync();
    return true;
}
bool SongParts::rename(int i,String alias) {
    alias=alias.trim();
    if (!exists(i) || alias.isEmpty() || alias==groups[size_t(i)].alias) return false;
    checkpoint();
    groups[size_t(i)].alias=alias;
    return true;
}
bool SongParts::hide(int i,bool hidden) {
    if (!exists(i) || groups[size_t(i)].hidden==hidden) return false;
    checkpoint();
    groups[size_t(i)].hidden=hidden;
    return true;
}
std::vector<int> SongParts::owners(int detection) const {
    std::vector<int> result;
    const auto* r=raw.passage(detection);
    if (!r) return result;
    for (int i=0;i<size();++i)
        for (auto piece:groups[size_t(i)].pieces)
            if (piece.key==r->key) { result.push_back(i); break; }
    return result;
}
int SongParts::addRegion(int region) {
    if (!raw.song() || region<0 || region>=int(raw.song()->regions.size())) return -1;
    const int key=raw.song()->regions[size_t(region)].key;
    if (lookup(key)>=0) return -1;
    checkpoint();
    groups.emplace_back().pieces.push_back({key,{}});
    const int slot=size()-1;
    sync();
    return slot;
}
int SongParts::recover(int detection) {
    const auto* r=raw.passage(detection);
    if (!r) return -1;
    const auto rows=owners(detection);
    int slot=-1;
    checkpoint();
    for (int i:rows) {
        auto& group=groups[size_t(i)];
        std::erase_if(group.pieces,[&](const auto& piece){ return piece.key==r->key; });
        if (group.pieces.empty()) {
            group={};
            if (slot<0) slot=i;
        }
    }
    // Pull only this source out of every split or merge. Preserve all
    // unrelated labels, edits and hidden states, including the other pieces.
    if (slot<0) { slot=size(); groups.emplace_back(); }
    groups[size_t(slot)].pieces.push_back({r->key,{}});
    return slot;
}
bool SongParts::merge(int from,int into,String alias) {
    if (!exists(from) || !exists(into) || from==into) return false;
    checkpoint();
    auto& dest=groups[size_t(into)];
    auto& src=groups[size_t(from)];
    dest.pieces.insert(dest.pieces.end(),src.pieces.begin(),src.pieces.end());
    // Rejoining complementary pieces restores the original profile, pan
    // bounds and meter. Coalesce nested cuts from the inside out.
    auto& pieces=dest.pieces;
    for (size_t i=0;i<pieces.size();++i) {
        for (size_t j=i+1;j<pieces.size();) {
            auto& a=pieces[i].bounds;
            const auto& b=pieces[j].bounds;
            if (pieces[i].key==pieces[j].key &&
                ((a.left==b.left && a.right==b.right && (a.high==b.low || a.low==b.high)) ||
                 (a.low==b.low && a.high==b.high && (a.right==b.left || a.left==b.right)))) {
                a={std::min(a.low,b.low),std::max(a.high,b.high),std::min(a.left,b.left),std::max(a.right,b.right)};
                pieces.erase(pieces.begin()+j);
                j=i+1;
            } else ++j;
        }
    }
    if (alias.isNotEmpty()) dest.alias=alias;
    dest.hidden=false;
    src={};
    return true;
}
std::optional<SongParts::Cut> SongParts::cuts(int i,Axis axis) const {
    if (!visible(i)) return {};
    stage::Contributions bins;
    for (auto piece:groups[size_t(i)].pieces) {
        const auto* r=raw.passage(lookup(piece.key));
        if (!r || !r->passage.bins) continue;
        for (auto b:*r->passage.bins)
            if (piece.bounds.includes(b.hz,b.pan) && b.power>0) bins.push_back(b);
    }
    if (bins.size()<2) return {};
    const float a=quantile(bins,axis,.02f), b=quantile(bins,axis,.98f);
    if (b-a<(axis==Axis::frequency ? 1.f : .02f)) return {};
    const float lower=quantile(bins,axis,.25f),upper=quantile(bins,axis,.75f);
    const float mid=std::clamp((lower+upper)*.5f,std::lerp(a,b,.1f),std::lerp(a,b,.9f));
    return Cut{std::nextafter(a,b),mid,b};
}
std::array<SongParts::Group,2> SongParts::partition(int i,Axis axis,float threshold) const {
    const bool hz=axis==Axis::frequency;
    const auto prefix=name(i);
    Group lo{prefix+(hz ? " low" : " A")},hi{prefix+(hz ? " high" : " B")};
    for (auto piece:groups[size_t(i)].pieces) {
        auto lower=piece,upper=piece;
        auto& end=hz ? lower.bounds.high : lower.bounds.right;
        auto& begin=hz ? upper.bounds.low : upper.bounds.left;
        if (threshold>=end) { lo.pieces.push_back(piece); continue; }
        if (threshold<=begin) { hi.pieces.push_back(piece); continue; }
        end=begin=threshold;
        lo.pieces.push_back(lower); hi.pieces.push_back(upper);
    }
    return {std::move(lo),std::move(hi)};
}
void SongParts::addTo(stage::SpectralSolo::Target& target,const Group& group) const {
    for (auto piece:group.pieces)
        if (auto* r=raw.passage(lookup(piece.key))) target.add(*r,piece.bounds);
}
SongParts::Targets SongParts::previewSplit(int i,Axis axis,float threshold) const {
    Targets pair;
    if (!visible(i)) return pair;
    const auto children=partition(i,axis,threshold);
    for (size_t side=0;side<2;++side) addTo(pair[side],children[side]);
    return pair;
}
int SongParts::split(int i,Axis axis,float threshold) {
    const auto cut=cuts(i,axis);
    if (!cut || !std::isfinite(threshold) || threshold<cut->low || threshold>cut->high) return -1;
    auto [lo,hi]=partition(i,axis,threshold);
    checkpoint();
    groups[size_t(i)]=std::move(lo);
    groups.push_back(std::move(hi));
    return size()-1;
}

stage::SpectralSolo::Target SongParts::target(int i) const {
    return target(std::set<int>{i});
}
stage::SpectralSolo::Target SongParts::target(const std::set<int>& slots) const {
    stage::SpectralSolo::Target result;
    for (int i:slots) if (visible(i)) addTo(result,groups[size_t(i)]);
    return result;
}

void PartMonitor::toggle(int slot,bool mute) {
    auto& selection=mute ? mutes : solos;
    (mute ? solos : mutes).erase(slot);
    if (!selection.erase(slot)) selection.insert(slot);
}
void PartMonitor::merged(int from,int into) {
    if (solos.erase(from)) solos.insert(into);
    if (mutes.erase(from)) mutes.insert(into);
    if (solos.contains(into)) mutes.erase(into);
}
void PartMonitor::split(int first,int second) {
    if (solos.contains(first)) solos.insert(second);
    if (mutes.contains(first)) mutes.insert(second);
}
void PartMonitor::prune(const SongParts& map) {
    for (auto* slots:{&solos,&mutes})
        std::erase_if(*slots,[&](int i){return !map.visible(i);});
}

std::optional<stage::Object> SongParts::example(int i) const {
    const auto* r=passage(i);
    if (!r) return {};
    Measurements observations(size_t(raw.size()),nullptr);
    observations[size_t(lookup(r->key))]=&r->passage;
    return measure(i,observations,.8f);
}
float SongParts::priority(int i,float level) const {
    const auto base=source(i);
    const auto* r=raw.passage(base);
    if (!r) return -120;
    return .45f*level+.55f*(level-r->meanDb)+(named(i) || base<raw.nameCount() ? 3.f : 0.f);
}

std::optional<stage::Object> SongParts::measure(int i,const Measurements& observations,float coverage) const {
    if (!exists(i)) return {};
    const auto& group=groups[size_t(i)];
    if (group.pieces.size()==1 && group.pieces.front().bounds==Bounds{}) {
        if (auto* o=observations[size_t(source(i))]) return *o;
        return {};
    }
    // Combine only bins owned by the observed sources. Two pieces of the
    // same source are disjoint, so merging a split does not double power.
    stage::Contributions bins;
    const stage::Object* strongest=nullptr;
    float peak=0,total=0,direct=0,reflected=0;
    for (const auto& piece:group.pieces) {
        const auto index=lookup(piece.key);
        const auto* o=index<0 ? nullptr : observations[size_t(index)];
        if (!o || !o->bins) continue;
        float accepted=0,all=0;
        for (auto b:*o->bins) {
            all+=b.power;
            if (b.power<=0 || !piece.bounds.includes(b.hz,b.pan)) continue;
            bins.push_back(b); accepted+=b.power;
        }
        if (accepted<=0) continue;
        if (accepted>peak) { strongest=o; peak=accepted; }
        total+=accepted;
        direct+=o->directPower*(accepted/all);
        reflected+=o->reflectedPower*(accepted/all);
    }
    if (!strongest || total<=1e-8f) return {};
    auto o=*strongest;
    o.spectrum={}; o.bins.reset();
    float logHz=0,pan=0,maxPower=0;
    for (const auto& b:bins) {
        if (b.power>maxPower) {maxPower=b.power; o.peakHz=b.hz;}
        pan+=b.power*b.pan;
        logHz+=b.power*std::log2(b.hz);
        const int k=std::clamp(int(std::round(4*std::log2(b.hz/20))),0,stage::frequencyBands-1);
        o.spectrum[size_t(k)]+=b.power;
    }
    o.peakShare=maxPower/total;
    o.pan=pan/total; o.centreHz=std::exp2(logHz/total);
    const float tail=.5f*(1-coverage);
    o.lowHz=quantile(bins,Axis::frequency,tail); o.highHz=quantile(bins,Axis::frequency,1-tail);
    o.left=std::min(o.pan,quantile(bins,Axis::pan,.05f));
    o.right=std::max(o.pan,quantile(bins,Axis::pan,.95f));
    const float delta=levelChange(total)-o.rmsDbfs;
    o.rmsDbfs+=delta;
    o.belowLoudestDb=std::min(0.f,o.belowLoudestDb+delta);
    o.relativeDb=std::min(0.f,o.relativeDb+delta);
    o.directPower=direct; o.reflectedPower=reflected;
    o.levelDb=levelChange(direct+reflected);
    return o;
}

var SongParts::save() const {
    auto encode=[](const Layout& layout) {
        Array<var> rows;
        for (const auto& g:layout) {
            Array<var> parts;
            for (auto piece:g.pieces) {
                const auto& b=piece.bounds;
                parts.add(var(Array<var>{piece.key,b.low,b.high,b.left,b.right}));
            }
            rows.add(var(Array<var>{g.alias,g.hidden,var(parts)}));
        }
        return var(rows);
    };
    Array<var> states;
    for (auto& layout:past) states.add(encode(layout));
    states.add(encode(groups));
    return states;
}
bool SongParts::restore(const var& saved) {
    auto* states=saved.getArray();
    if (!states || states->isEmpty() || states->size()>historyLimit+1) return false;
    std::vector<Layout> decoded;
    for (auto& state:*states) {
        auto* rows=state.getArray();
        if (!rows) return false;
        auto& layout=decoded.emplace_back();
        for (const auto& row:*rows) {
            if (!row.isArray() || row.size()!=3 || !row[0].isString() || !row[1].isBool() || !row[2].isArray()) return false;
            auto& g=layout.emplace_back();
            g.alias=row[0].toString(); g.hidden=bool(row[1]);
            for (const auto& entry:*row[2].getArray()) {
                if (!entry.isArray() || entry.size()!=5 || !entry[0].isInt()) return false;
                Bounds b{float(entry[1]),float(entry[2]),float(entry[3]),float(entry[4])};
                if (!(b.low>=0 && b.high<=20001 && b.low<b.high && b.left>=-1 && b.right<=2 && b.left<b.right)) return false;
                g.pieces.push_back({int(entry[0]),b});
            }
        }
    }
    groups=std::move(decoded.back()); decoded.pop_back();
    past=std::move(decoded); future.clear(); sync();
    return true;
}
