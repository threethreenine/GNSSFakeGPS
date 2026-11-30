// Host-side test shim: WPP tracing compiles away.
#pragma once
#define TraceEvents(...) ((void)0)
