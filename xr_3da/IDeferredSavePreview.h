#pragma once

// Optional renderer capability. The menu hides itself until the renderer
// has captured and written the clean game frame for every queued save.
class IDeferredSavePreview
{
public:
    virtual void QueueGameSaveScreenshot(const char* path) = 0;
    virtual bool GameSaveScreenshotPending() const = 0;
protected:
    ~IDeferredSavePreview() = default;
};
