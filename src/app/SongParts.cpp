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
    for (const auto& g:groups) for (const auto& piece:g.pieces) present.insert(piece.key);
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
        for (const auto& piece:groups[size_t(i)].pieces)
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
    bool full=false;
    for (const auto& piece:groups[size_t(i)].pieces) {
        const auto* r=raw.passage(lookup(piece.key));
        if (!r) continue;
        const float power=powerIn(r->passage,piece.bounds);
        // A short correction should not replace a part's usual jump point.
        const bool whole=piece.span==Span{};
        if (!best || (whole!=full ? whole : power>bestPower)) {best=r; bestPower=power; full=whole;}
    }
    return best;
}
double SongParts::exampleTime(int i,double sampleRate) const {
    const auto* r=passage(i);
    if (!r || sampleRate<=0) return 0.;
    for (const auto& p:pieces(i)) if (p.key==r->key) {
        const double example=p.timing.model ? p.timing.model->example[p.timing.second] : r->sample/sampleRate;
        if (p.span.contains(example)) return example;
    }
    double fallback=0,best=-1;
    for (const auto& p:pieces(i)) {
        if (p.key!=r->key) continue;
        // The best example may have moved. Prefer an observed phrase
        // still owned by this row, otherwise land inside its longest span.
        for (auto phrase:r->phrases) {
            const double a=std::max(p.span.start,phrase.begin/sampleRate);
            const double b=std::min(p.span.end,phrase.end/sampleRate);
            if (a<b) return (a+b)*.5;
        }
        const double length=p.span.end-p.span.start;
        if (length>best) {
            best=length;
            fallback=p.span.start+(std::isfinite(length) ? std::min(.1,length/2) : 0.);
        }
    }
    return fallback;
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
        for (const auto& piece:groups[size_t(i)].pieces)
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
namespace {
// Rejoin neighbours only when every other dimension of the selection
// matches. Recheck earlier pieces after joining a nested split.
void coalesce(std::vector<SongParts::Piece>& pieces) {
    for (size_t i=0;i<pieces.size();) {
        auto& p=pieces[i];
        const auto match=[&](const auto& q) {
            if (p.key!=q.key) return false;
            auto& a=p.bounds;
            const auto& b=q.bounds;
            if (p.span!=q.span) {
                if (a!=b || p.timing!=q.timing || (p.span.end!=q.span.start && p.span.start!=q.span.end)) return false;
                p.span={std::min(p.span.start,q.span.start),std::max(p.span.end,q.span.end)};
            } else if (p.timing!=q.timing) {
                if (a!=b || !p.timing.model || p.timing.model!=q.timing.model) return false;
                p.timing={};
            } else {
                if (!(a.left==b.left && a.right==b.right && (a.high==b.low || a.low==b.high)) &&
                    !(a.low==b.low && a.high==b.high && (a.right==b.left || a.left==b.right))) return false;
                a={std::min(a.low,b.low),std::max(a.high,b.high),std::min(a.left,b.left),std::max(a.right,b.right)};
            }
            p.assigned=p.span!=SongParts::Span{} && (p.assigned || q.assigned);
            return true;
        };
        auto next=std::find_if(pieces.begin()+i+1,pieces.end(),match);
        if (next==pieces.end()) ++i;
        else { pieces.erase(next); i=0; }
    }
}
}

SongParts::Status SongParts::status(int i,double seconds) const {
    auto result=Status::outside;
    if (visible(i)) for (const auto& p:pieces(i)) if (p.span.contains(seconds) && lookup(p.key)>=0) {
        if (p.assigned) return Status::assigned;
        result=Status::regular;
    }
    return result;
}
bool SongParts::overlaps(int i,Span range) const {
    if (!visible(i) || !(range.start<range.end)) return false;
    for (const auto& p:pieces(i))
        if (range.start<p.span.end && range.end>p.span.start && lookup(p.key)>=0) return true;
    return false;
}
bool SongParts::crossesEdit(int i,double before,double now) const {
    for (const auto& p:pieces(i))
        if ((before<p.span.start && now>=p.span.start) || (before<p.span.end && now>=p.span.end)) return true;
    return false;
}
int SongParts::assign(int from,int into,Span range,double duration,String newName) {
    newName=newName.trim();
    if (from==into || (into<0 ? newName.isEmpty() : !visible(into)) ||
        !std::isfinite(duration) || !(range.start>=0 && range.end<=duration) ||
        (range.start==0 && range.end==duration) || !overlaps(from,range)) return -1;
    if (range.end==duration) range.end=Span{}.end;
    checkpoint();
    if (into<0) {
        into=size();
        groups.emplace_back().alias=newName;
    }
    auto& sourceGroup=groups[size_t(from)];
    auto& destination=groups[size_t(into)].pieces;
    std::vector<Piece> keep;
    for (auto p:sourceGroup.pieces) {
        const auto original=p.span;
        p.span={std::max(original.start,range.start),std::min(original.end,range.end)};
        if (p.span.start>=p.span.end) { p.span=original; keep.push_back(p); continue; }
        destination.push_back(p);
        destination.back().assigned=true;
        if (original.start<p.span.start) keep.push_back({p.key,p.bounds,p.timing,{original.start,p.span.start},p.assigned});
        if (p.span.end<original.end) keep.push_back({p.key,p.bounds,p.timing,{p.span.end,original.end},p.assigned});
    }
    sourceGroup.pieces=std::move(keep);
    if (sourceGroup.pieces.empty()) sourceGroup={};
    coalesce(destination);
    return into;
}
bool SongParts::merge(int from,int into,String alias) {
    if (!exists(from) || !exists(into) || from==into) return false;
    checkpoint();
    auto& dest=groups[size_t(into)];
    auto& src=groups[size_t(from)];
    dest.pieces.insert(dest.pieces.end(),src.pieces.begin(),src.pieces.end());
    coalesce(dest.pieces);
    if (alias.isNotEmpty()) dest.alias=alias;
    dest.hidden=false;
    src={};
    return true;
}
std::optional<SongParts::Cut> SongParts::cuts(int i,Axis axis) const {
    if (!visible(i)) return {};
    stage::Contributions bins;
    for (const auto& piece:groups[size_t(i)].pieces) {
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
    for (const auto& piece:groups[size_t(i)].pieces) {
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
    for (const auto& piece:group.pieces)
        if (auto* r=raw.passage(lookup(piece.key))) {
            // Keep the row's usual listening boost outside a local edit.
            const auto previousGain=target.gainDb;
            target.add(*r,piece.bounds);
            if (piece.assigned && target.masks.size()>1) target.gainDb=previousGain;
            target.masks.back().timing=piece.timing;
            target.masks.back().span=piece.span;
        }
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
    return keep(i,partition(i,axis,threshold));
}
bool SongParts::canSplitByTiming(int i) const {
    if (!visible(i)) return false;
    const auto& pieces=groups[size_t(i)].pieces;
    return std::none_of(pieces.begin(),pieces.end(),[](const auto& p){return bool(p.timing.model);});
}
std::array<SongParts::Group,2> SongParts::timedGroups(int i,Timing model) const {
    std::array<Group,2> pair{groups[size_t(i)],groups[size_t(i)]};
    for (int side=0;side<2;++side) {
        pair[side].alias=name(i)+(side ? " B" : " A");
        for (auto& piece:pair[side].pieces) piece.timing={model,side==1};
    }
    return pair;
}
SongParts::Targets SongParts::previewTiming(int i,Timing model) const {
    Targets pair;
    if (!model || !canSplitByTiming(i)) return pair;
    const auto children=timedGroups(i,model);
    for (size_t side=0;side<2;++side) addTo(pair[side],children[side]);
    return pair;
}
int SongParts::splitByTiming(int i,Timing model) {
    if (!model || !canSplitByTiming(i)) return -1;
    return keep(i,timedGroups(i,model));
}
int SongParts::keep(int i,std::array<Group,2> pair) {
    checkpoint();
    groups[size_t(i)]=std::move(pair[0]);
    groups.push_back(std::move(pair[1]));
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

std::optional<stage::Object> SongParts::measure(int i,const Measurements& observations,float coverage,double seconds,double clock) const {
    if (!exists(i)) return {};
    const auto& group=groups[size_t(i)];
    if (clock<0) clock=seconds;
    if (clock<0) {
        // Static guide: inspect a single instant, so a piece with a hole
        // in the middle never counts twice.
        const auto* r=passage(i);
        for (const auto& p:group.pieces) if (p.key==r->key) {clock=p.span.start; break;}
    }
    const Piece* single=nullptr;
    for (const auto& p:group.pieces) if (p.span.contains(clock)) {
        if (single) { single=nullptr; break; }
        single=&p;
    }
    if (single && single->bounds==Bounds{} && !single->timing.model) {
        const auto index=lookup(single->key);
        if (index>=0 && observations[size_t(index)]) return *observations[size_t(index)];
        return {};
    }
    // Combine only bins owned by the observed sources. Two pieces of the
    // same source are disjoint, so merging a split does not double power.
    stage::Contributions bins;
    const stage::Object* strongest=nullptr;
    float peak=0,total=0,direct=0,reflected=0;
    for (const auto& piece:group.pieces) {
        if (!piece.span.contains(clock)) continue;
        const auto index=lookup(piece.key);
        const auto* o=index<0 ? nullptr : observations[size_t(index)];
        if (!o || !o->bins) continue;
        float accepted=0,all=0;
        const auto& timing=piece.timing;
        const float activity=timing.model ? timing.model->activity(seconds) : 0;
        for (auto b:*o->bins) {
            all+=b.power;
            if (b.power<=0 || !piece.bounds.includes(b.hz,b.pan)) continue;
            if (timing.model) {
                const float share=timing.model->share(b.hz,activity);
                b.power*=timing.second ? 1-share : share;
                if (b.power<=0) continue;
            }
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
    // Store one model per timing split, shared by both children and all
    // undo states. The five base fields can be followed by a timing
    // index and side. A final [start, end, assigned] array marks a time
    // edit. End -1 denotes the end of the recording.
    std::vector<Timing> models;
    auto encode=[&](const Layout& layout) {
        Array<var> rows;
        for (const auto& g:layout) {
            Array<var> parts;
            for (const auto& piece:g.pieces) {
                const auto& b=piece.bounds;
                Array<var> entry{piece.key,b.low,b.high,b.left,b.right};
                if (const auto& t=piece.timing; t.model) {
                    const auto it=std::find(models.begin(),models.end(),t.model);
                    const int index=int(it-models.begin());
                    if (it==models.end()) models.push_back(t.model);
                    entry.add(index); entry.add(t.second);
                }
                if (piece.span!=Span{})
                    entry.add(var(Array<var>{piece.span.start,std::isfinite(piece.span.end) ? piece.span.end : -1.,piece.assigned}));
                parts.add(var(entry));
            }
            rows.add(var(Array<var>{g.alias,g.hidden,var(parts)}));
        }
        return var(rows);
    };
    Array<var> states;
    for (auto& layout:past) states.add(encode(layout));
    states.add(encode(groups));
    if (models.empty()) return states;
    Array<var> encoded;
    for (const auto& model:models) {
        auto profile=[](const auto& bins) {
            Array<var> data;
            for (auto x:bins) data.add(x);
            return var(data);
        };
        encoded.add(var(Array<var>{model->step,profile(model->a),profile(model->b),
            model->example[0],model->example[1],Base64::toBase64(model->balance.data(),model->balance.size())}));
    }
    auto* result=new DynamicObject;
    result->setProperty("timing",encoded);
    result->setProperty("states",states);
    return var(result);
}
bool SongParts::restore(const var& saved) {
    std::vector<Timing> models;
    if (saved.getDynamicObject()) {
        const auto* encoded=saved["timing"].getArray();
        if (!encoded) return false;
        for (const auto& entry:*encoded) {
            if (!entry.isArray() || entry.size()!=6 || !entry[5].isString()) return false;
            auto model=std::make_shared<stage::TimingSplit>();
            model->step=double(entry[0]);
            if (!(model->step>0 && model->step<=3600)) return false;
            for (int side=0;side<2;++side) {
                const auto& values=entry[1+side];
                auto& spectrum=side ? model->b : model->a;
                if (!values.isArray() || values.size()!=int(spectrum.size())) return false;
                double power=0;
                for (int k=0;k<values.size();++k) {
                    const auto x=float(values[k]);
                    if (!(x>=0 && x<=1.001f)) return false;
                    spectrum[size_t(k)]=x; power+=x*x;
                }
                if (std::abs(power-1)>.01) return false;
            }
            MemoryOutputStream data;
            if (entry[5].toString().length()>161000 || !Base64::convertFromBase64(data,entry[5].toString()) ||
                data.getDataSize()<2 || data.getDataSize()>120002) return false;
            auto* first=static_cast<const std::uint8_t*>(data.getData());
            model->balance.assign(first,first+data.getDataSize());
            model->example={double(entry[3]),double(entry[4])};
            for (double t:model->example) if (!(t>=0 && t<model->step*model->balance.size())) return false;
            models.push_back(model);
        }
    }
    auto* states=saved.getDynamicObject() ? saved["states"].getArray() : saved.getArray();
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
                if (!entry.isArray() || entry.size()<5 || entry.size()>8 || !entry[0].isInt()) return false;
                Bounds b{float(entry[1]),float(entry[2]),float(entry[3]),float(entry[4])};
                if (!(b.low>=0 && b.high<=20001 && b.low<b.high && b.left>=-1 && b.right<=2 && b.left<b.right)) return false;
                stage::TimingChoice timing;
                if (entry.size()>=7) {
                    if (!entry[5].isInt() || !entry[6].isBool()) return false;
                    const int model=int(entry[5]);
                    if (model<0 || model>=int(models.size())) return false;
                    timing={models[size_t(model)],bool(entry[6])};
                }
                Span span;
                bool assigned=false;
                if (entry.size()%2==0) {
                    const auto& interval=entry[entry.size()-1];
                    auto numeric=[](const var& v){return v.isDouble() || v.isInt() || v.isInt64();};
                    if (!interval.isArray() || interval.size()!=3 || !numeric(interval[0]) ||
                        !numeric(interval[1]) || !interval[2].isBool()) return false;
                    assigned=bool(interval[2]);
                    span.start=double(interval[0]);
                    if (double(interval[1])!=-1) span.end=double(interval[1]);
                    if (!(span.start>=0 && span.start<span.end) || !std::isfinite(double(interval[1]))) return false;
                }
                g.pieces.push_back({int(entry[0]),b,timing,span,assigned});
            }
        }
    }
    groups=std::move(decoded.back()); decoded.pop_back();
    past=std::move(decoded); future.clear(); sync();
    return true;
}
