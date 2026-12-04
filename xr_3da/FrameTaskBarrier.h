#pragma once

// Called by the render owner before reset/unload or the next frame.
// On return no submitted frame callback retains a borrowed resource.
ENGINE_API void WaitForFrameTasks();
