#pragma once
#include <juce_core/juce_core.h>
#include <cmath>

namespace passage {
inline juce::String stamp(double seconds) {
    const auto ms=std::llround(seconds*1000);
    return juce::String(ms/60000)+":"+juce::String(ms/1000%60).paddedLeft('0',2)+"."+juce::String(ms%1000).paddedLeft('0',3);
}
inline double parseTime(juce::String text) {
    const auto minutes=text.upToFirstOccurrenceOf(":",false,false);
    if (text.containsChar(':') && (minutes.isEmpty() || !minutes.containsOnly("0123456789"))) return -1;
    const auto s=text.containsChar(':') ? text.fromFirstOccurrenceOf(":",false,false) : text;
    if (!s.containsOnly("0123456789.") || s.removeCharacters(".").isEmpty() ||
        s.fromFirstOccurrenceOf(".",false,false).containsChar('.')) return -1;
    if (!text.containsChar(':')) return s.getDoubleValue();
    return s.getDoubleValue()<60 ? 60*minutes.getDoubleValue()+s.getDoubleValue() : -1;
}
}
