#include "SplitPreview.h"
#include <algorithm>
#include <cmath>
#include <numeric>

void SplitPreview::Profile::add(float position,float power,int frame) {
    if (!(power>0)) return;
    auto& column=columns[position];
    column.energy[size_t(frame)]+=power;
    column.power+=power;
}

SplitPreview::Profile::Suggestion SplitPreview::Profile::suggest(Axis axis,SongParts::Cut limits) const {
    const bool hz=axis==Axis::frequency;
    auto scale=[hz](float v){return hz ? std::log2(v) : v;};
    Suggestion best{limits.mid,0,limits.low,limits.high};
    double total=0,sum=0,squared=0;
    Envelope all{},a{};
    for (const auto& [value,column]:columns) {
        const double x=scale(value);
        total+=column.power;
        sum+=x*column.power;
        squared+=x*x*column.power;
        for (int j=0;j<frames;++j) all[j]+=column.energy[j];
    }
    if (total<=0) return best;
    const double variance=std::max(1.e-10,squared/total-std::pow(sum/total,2));
    double lower=0,moment=0,balance=0;
    float fallback=limits.mid;
    // Test boundaries between measured values. Favour two compact groups,
    // a quiet gap, substantial power on each side, and different rhythms.
    // Restrict the cut itself to the part's measured example so both boxes
    // can still be drawn when jumping to that example.
    for (auto it=columns.begin();it!=columns.end();++it) {
        const auto& [value,column]=*it;
        lower+=column.power;
        moment+=scale(value)*column.power;
        for (int j=0;j<frames;++j) a[j]+=column.energy[j];
        if (lower>=.01*total) best.low=std::min(best.low,value);
        if (lower-column.power<=.99*total) best.high=std::max(best.high,value);
        auto next=std::next(it);
        if (next==columns.end() || lower<.02*total || lower>.98*total) continue;
        const float midpoint=hz ? std::sqrt(value*next->first) : .5f*(value+next->first);
        const float point=std::clamp(midpoint,limits.low,limits.high);
        if (point<=value || point>next->first) continue;
        const double f=lower/total,delta=(sum-moment)/(total-lower)-moment/lower;
        if (f*(1-f)>balance) {balance=f*(1-f); fallback=point;}
        const double compact=std::clamp(f*(1-f)*delta*delta/variance,0.,1.);
        const double spacing=std::min(1.,delta/(hz ? .7 : .26));
        double together=0;
        for (int j=0;j<frames;++j)
            together+=std::sqrt(a[j]*std::max(0.f,all[j]-a[j]));
        const double similarity=std::clamp(together/std::sqrt(lower*(total-lower)),0.,1.);
        // Measure the power near the boundary relative to a uniform band.
        const double radius=.13*delta;
        double near=0;
        const float x=scale(point);
        auto first=columns.lower_bound(hz ? std::exp2(x-radius) : x-radius);
        for (;first!=columns.end() && scale(first->first)<x+radius;++first) near+=first->second.power;
        // Two neighbouring low FFT bins may look far apart on a log
        // display even when they are just one broad peak.
        const double gap=std::max(0.,1.-near/(.20*total));
        const double independent=std::min(1.,(1.-similarity)*4.);
        const bool resolved=!hz || next->first-value>1.5f*binWidth || near>0;
        const float score=float(compact*spacing*std::sqrt(4*f*(1-f))*(.20+(resolved ? .80*gap : 0.))*
                                (hz ? .18+.82*independent : .72+.28*independent));
        if (score>best.score) {best.point=point; best.score=score;}
    }
    if (!best.clear()) best.point=fallback;
    return best;
}

std::shared_ptr<SplitPreview> SplitPreview::load(std::unique_ptr<juce::AudioFormatReader> reader,
                                                double rate,double start,const Target& target) {
    if (!reader || reader->numChannels!=2 || reader->sampleRate<=0 || rate<=0 || reader->lengthInSamples<1) return {};
    auto clip=std::make_shared<SplitPreview>();
    clip->rate=rate;
    const double sourceRate=reader->sampleRate;
    const auto duration=reader->lengthInSamples/sourceRate;
    clip->start=std::clamp(start,0.,std::max(0.,duration-seconds));
    const auto first=std::llround(clip->start*sourceRate);
    const int count=std::max(1,int(std::llround(std::min(duration,seconds)*rate)));
    clip->input.setSize(2,count);
    if (sourceRate==rate) {
        if (!reader->read(&clip->input,0,count,first,true,true)) return {};
    } else {
        juce::AudioFormatReaderSource source(reader.get(),false);
        juce::ResamplingAudioSource converted(&source,false,2);
        converted.setResamplingRatio(sourceRate/rate);
        converted.prepareToPlay(512,rate);
        source.setNextReadPosition(first);
        for (int i=0;i<count;i+=512) converted.getNextAudioBlock({&clip->input,i,std::min(512,count-i)});
        converted.releaseResources();
    }
    clip->frequency.binWidth=float(rate/(4*stage::SpectralSolo::hop));
    clip->original=clip->solo(target,&clip->frequency,&clip->pan);
    return clip;
}

SplitPreview::Audio SplitPreview::solo(const Target& target,Profile* hz,Profile* stereo) const {
    using Filter=stage::SpectralSolo;
    Filter filter(rate,target);
    filter.startAt(start);
    constexpr int hop=Filter::hop;
    const int n=input.getNumSamples();
    auto output=std::make_shared<Buffer>(2,n);
    Buffer dry(2,hop),wet(2,hop);
    stage::Contributions bins;
    for (int i=0;i<n+Filter::latency;i+=hop) {
        dry.clear();
        if (i<n) for (int ch=0;ch<2;++ch) dry.copyFrom(ch,0,input,ch,i,std::min(hop,n-i));
        filter.process(dry.getReadPointer(0),dry.getReadPointer(1),wet.getWritePointer(0),wet.getWritePointer(1),
                       hz ? &bins : nullptr);
        const int centre=i-hop;
        if (hz && stereo && centre>=0 && centre<n) {
            const int frame=centre*Profile::frames/n;
            for (auto b:bins) {
                hz->add(b.hz,b.power,frame);
                stereo->add(std::round(200*b.pan)/200,b.power,frame);
            }
        }
        const int pos=i-Filter::latency;
        if (pos>=0) for (int ch=0;ch<2;++ch) output->copyFrom(ch,pos,wet,ch,0,std::min(hop,n-pos));
    }
    const int fade=std::min(n/2,int(.006*rate));
    if (fade>0) {
        output->applyGainRamp(0,fade,0,1);
        output->applyGainRamp(n-fade,fade,1,0);
    }
    return output;
}

SplitPreview::Pair SplitPreview::render(const SongParts::Targets& targets) const {
    auto power=[](const Buffer& audio) {
        double p=0;
        for (int ch=0;ch<2;++ch) p+=std::pow(double(audio.getRMSLevel(ch,0,audio.getNumSamples())),2);
        return p;
    };
    Pair pair{solo(targets[0]),solo(targets[1])};
    pair.powerA=power(*pair.a); pair.powerB=power(*pair.b);
    return pair;
}

bool SplitPreview::Pair::audible() const {
    return std::min(powerA,powerB)>std::max(1.e-11,.00001*(powerA+powerB));
}

// Stream the recording once, keeping only the selected part's short-time
// power. The four-second listening loop never limits the training material.
stage::TimingResult SplitPreview::learn(juce::AudioFormatReader& reader,const Target& target,
                                        const std::function<bool(int)>& progress) {
    using Filter=stage::SpectralSolo;
    constexpr int hop=Filter::hop;
    const auto n=reader.lengthInSamples;
    const auto rate=reader.sampleRate;
    if (n<=0 || rate<=0 || reader.numChannels!=2 || target.masks.empty()) return {};
    // Limit working memory for very long recordings.
    const int hops=std::max({1,juce::roundToInt(.03*rate/hop),int(n/(120000LL*hop)+1)});
    const auto stride=juce::int64(hop)*hops;
    const double step=stride/rate;
    Filter filter(rate,target,Filter::Output::stem);
    Buffer dry(2,hop),wet(2,hop);
    stage::Contributions bins;
    std::vector<stage::TimingSplit::Spectrum> frames(size_t(n/stride+2));
    for (juce::int64 pos=0;pos<n+hop;pos+=hop) {
        if (pos%(32*hop)==0 && !progress(int(92.*pos/n))) return {};
        dry.clear();
        const auto count=int(std::clamp<juce::int64>(n-pos,0,hop));
        if (count && !reader.read(&dry,0,count,pos,true,true)) return {};
        filter.process(dry.getReadPointer(0),dry.getReadPointer(1),wet.getWritePointer(0),wet.getWritePointer(1),&bins);
        if (pos>=hop) stage::TimingSplit::accumulate(frames[size_t((pos-hop+stride/2)/stride)],bins);
    }
    return stage::learnTiming(std::move(frames),step,[&]{return !progress(95);});
}
