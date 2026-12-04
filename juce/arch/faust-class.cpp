/************************************************************************
 Architecture of the JUCE plugin (juce/Source/FableEngine.h): the bare Faust
 class, with the dsp, UI and Meta definitions it derives from inlined (-i),
 so that the voice and the effect compile side by side in one file.
 ************************************************************************/

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "faust/gui/UI.h"
#include "faust/gui/meta.h"
#include "faust/dsp/dsp.h"

<<includeIntrinsic>>

<<includeclass>>
