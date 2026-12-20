// Standalone compile check: this header must compile as the first
// include, without project platform/strict-mode definitions.
#include "common/communication/Message.hpp"

#if defined(__linux__)
// Reference the type so an empty (guard-skipped) header cannot pass.
using StandaloneMessageCheck = common::communication::Message<int>;
#endif
