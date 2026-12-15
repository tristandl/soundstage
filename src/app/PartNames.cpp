#include "PartNames.h"
#include <algorithm>
#include <cmath>
#include <numeric>

using namespace juce;

PartNames::PartNames() {
    for (const auto* name:stage::instrumentNames) parts.push_back({name,familyFor(name)});
    parts.push_back({"Horns"});
}
void PartNames::useSong(std::shared_ptr<const stage::SongIndex> song) {
    retained.clear(); index=std::move(song); resolve();
}
void PartNames::retainRegions(std::set<int> keys) {
    if (keys==retained) return;
    retained=std::move(keys);
    resolve();
}
void PartNames::resolve() {
    suggestions={}; discovered.clear();
    if (!index) return;
    std::vector<SongSuggestions::Prompt> prompts;
    for (const auto& p:parts) {
        SongSuggestions::Prompt prompt{p.name,{},0};
        if (p.example) {prompt.example=p.example->shape; prompt.examplePan=p.example->pan;}
        prompts.push_back(std::move(prompt));
    }
    suggestions.resolve(*index,prompts);
    // Keep previously edited scan cells addressable after a prompt change.
    for (int i=0;i<int(index->regions.size());++i)
        if (retained.contains(index->regions[size_t(i)].key)) suggestions.includeRegion(i);
    for (int i=nameCount();i<int(findings().size());++i) {
        const auto& r=*passage(i);
        const String side=r.pan<-.15f ? "L" : r.pan>.15f ? "R" : "C";
        const auto band=r.hz>=1000 ? String(r.hz/1000,1)+"k" : String(roundToInt(r.hz))+" Hz";
        discovered.add(side+" "+band);
    }
}
const stage::SongRegion* PartNames::passage(int part) const {
    if (!index || part<0 || part>=int(findings().size())) return nullptr;
    const int j=findings()[size_t(part)].region;
    return j<0 ? nullptr : &index->regions[size_t(j)];
}
int PartNames::familyFor(const String& name) {
    for (size_t i=0;i<stage::instrumentNames.size();++i)
        if (name.equalsIgnoreCase(stage::instrumentNames[i])) return int(i);
    const auto lower=name.toLowerCase();
    if (lower=="bongo" || lower=="bongos" || lower=="sabar" || lower=="conga") return int(stage::Instrument::handDrum);
    if (lower=="kick drum" || lower=="bass drum") return int(stage::Instrument::kick);
    if (lower=="bass guitar") return int(stage::Instrument::bass);
    if (lower=="snare drum") return int(stage::Instrument::snare);
    return -1;
}
StringArray PartNames::names() const {
    StringArray list;
    for (const auto& entry:parts) list.add(entry.name);
    return list;
}
void PartNames::edit(const String& text) {
    auto list=StringArray::fromTokens(text,",\r\n",{});
    list.trim(); list.removeEmptyStrings(); list.removeDuplicates(true);
    std::vector<Entry> edited;
    for (const auto& name:list) {
        auto found=std::find_if(parts.begin(),parts.end(),[&](const Entry& e){return name.equalsIgnoreCase(e.name);});
        if (found==parts.end()) edited.push_back({name,familyFor(name)});
        else { edited.push_back(*found); edited.back().name=name; }
    }
    parts=std::move(edited); resolve();
}
std::optional<PartNames::Example> PartNames::exampleFor(const stage::Object& o) {
    const float total=std::accumulate(o.spectrum.begin(),o.spectrum.end(),0.f);
    if (total<=1e-12f) return {};
    Example example;
    for (size_t b=0;b<example.shape.size();++b) example.shape[b]=std::sqrt(o.spectrum[b]/total);
    example.pan=o.pan;
    return example;
}
void PartNames::assign(String name,const stage::Object& o,bool bindTrack) {
    name=name.trim();
    if (name.isEmpty()) return;
    int index=-1;
    for (int i=0;i<nameCount();++i) {
        auto& entry=parts[size_t(i)];
        if (entry.name.equalsIgnoreCase(name)) index=i;
        else if (bindTrack && entry.track==o.id) {
            entry.track=0;
            entry.example.reset();
        }
    }
    if (index<0) { index=nameCount(); parts.push_back({name,familyFor(name)}); }
    auto& entry=parts[size_t(index)];
    if (auto sample=exampleFor(o)) entry.example=sample;
    entry.track=bindTrack ? o.id : 0; resolve();
}
String PartNames::assignedName(int track) const {
    for (const auto& p:parts) if (track>0 && p.track==track) return p.name;
    return {};
}
void PartNames::clearTrackIds() {
    for (auto& entry:parts) entry.track=0;
}
PartNames::Match PartNames::match(const stage::Object& o,std::int64_t when) const {
    std::array<int,stage::instrumentNames.size()> familyIndex;
    familyIndex.fill(-1);
    std::optional<Example> sample;
    Match learned;
    float second=0;
    for (int i=0;i<nameCount();++i) {
        const auto& p=parts[size_t(i)];
        if (o.id>0 && p.track==o.id) return {i,1,true};
        if (!p.example) {
            if (p.family>=0) {
                auto& slot=familyIndex[size_t(p.family)];
                // Two names with the same stock cues need examples to distinguish them.
                slot=slot==-1 ? i : -2;
            }
            continue;
        }
        if (!sample) sample=exampleFor(o);
        if (!sample) continue;
        const auto& shape=sample->shape;
        float overlap=std::inner_product(shape.begin(),shape.end(),p.example->shape.begin(),0.f);
        const float score=overlap-.20f*std::abs(sample->pan-p.example->pan);
        if (score>learned.score) { second=learned.score; learned={i,score,false}; }
        else second=std::max(second,score);
    }
    if (learned.score>=.86f) return learned.score-second>=.045f ? learned : Match{};
    if (index) {
        const auto found=suggestions.match(o,*index,when);
        return {found.index,found.score,false};
    }
    int mask=0;
    for (size_t i=0;i<familyIndex.size();++i) if (familyIndex[i]>=0) mask|=1<<i;
    const int family=stage::suggestedInstrument(o.instrumentScores,mask,o.previousInstrument);
    return family>=0 ? Match{familyIndex[size_t(family)],o.instrumentScores[size_t(family)],false} : Match{};
}
var PartNames::save() const {
    Array<var> list;
    for (const auto& p:parts) {
        auto* item=new DynamicObject;
        item->setProperty("name",p.name);
        if (p.example) {
            Array<var> shape;
            for (float power:p.example->shape) shape.add(double(power));
            item->setProperty("shape",shape); item->setProperty("pan",double(p.example->pan));
        }
        list.add(var(item));
    }
    return list;
}
bool PartNames::restore(const var& list,const var& legacyMask) {
    std::vector<Entry> loaded;
    if (auto* items=list.getArray()) {
        for (const auto& value:*items) {
            const auto* item=value.getDynamicObject();
            if (!item || !item->getProperty("name").isString()) return false;
            auto name=item->getProperty("name").toString().trim();
            if (name.isEmpty()) return false;
            if (std::any_of(loaded.begin(),loaded.end(),[&](const auto& p){return name.equalsIgnoreCase(p.name);})) continue;
            Entry e{name,familyFor(name)};
            if (item->hasProperty("shape")) {
                auto* shape=item->getProperty("shape").getArray();
                const auto& pan=item->getProperty("pan");
                if (!shape || shape->size()!=stage::frequencyBands || (!pan.isDouble() && !pan.isInt())) return false;
                Example sample;
                sample.pan=float(pan);
                if (!std::isfinite(sample.pan) || std::abs(sample.pan)>1.00001f) return false;
                float norm=0;
                for (int i=0;i<shape->size();++i) {
                    const auto& v=(*shape)[i];
                    if (!v.isDouble() && !v.isInt()) return false;
                    const float x=float(v);
                    if (!std::isfinite(x) || x<0) return false;
                    sample.shape[size_t(i)]=x; norm+=x*x;
                }
                if (!std::isfinite(norm) || std::abs(norm-1)>.001f) return false;
                e.example=sample;
            }
            loaded.push_back(std::move(e));
        }
    } else if (list.isVoid() && legacyMask.isInt() && int(legacyMask)>=0 && int(legacyMask)<=stage::allInstruments) {
        for (size_t i=0;i<stage::instrumentNames.size();++i)
            if (int(legacyMask)&(1<<i)) loaded.push_back({stage::instrumentNames[i],int(i)});
    } else return false;
    parts=std::move(loaded); resolve();
    return true;
}
