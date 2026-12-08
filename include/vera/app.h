#pragma once

#include "window.h"
#include "ops/draw.h"
#include "ui/command.h"
#include "ui/commandQueue.h"

#include <math.h>

using namespace vera;
using namespace glm;

namespace vera {

class App {
public:

    App() = default;

    // run() = begin() + step() until the window closes or exit() + end(). On WASM run() hands the
    // loop to the browser (requestAnimationFrame) and returns; begin/step/end are native only.
    void run(WindowProperties _properties = WindowProperties());

    #if !defined(__EMSCRIPTEN__)
    // Drive the loop yourself (ex: to interleave other work, or render a fixed number of frames)
    void begin(WindowProperties _properties = WindowProperties());
    bool step();    // one frame; false (and nothing done) once the window closed or exit() was called
    void end();
    #endif

    virtual void setup() {};
    virtual void update() {};
    virtual void draw() {};
    virtual void close() {};

    virtual void windowResized() {};
    virtual void onWindowResize(int _width, int _height) {};

    virtual void keyPressed() {};
    virtual void onKeyPress(int _key) {};
    
    virtual void mouseMoved() {}
    virtual void onMouseMove(float _x, float _y) {};
    
    virtual void mouseClicked() {};
    virtual void mouseDoubleClicked() {};
    virtual void mousePressed() {};
    virtual void onMousePress(float _x, float _y, int _button) {};

    virtual void mouseReleased() {}
    virtual void onMouseRelease(float _x, float _y, int _button) {};

    virtual void mouseDragged() {};
    virtual void onMouseDrag(float _x, float _y, int _button) {};

    virtual void onScroll(float _yoffset) {};

    virtual void onDrop(int _count, const char** _paths) {};

    virtual void save(const std::string& _path = "", bool _exitOnDone = false);
    virtual void beginExport(int _width, int _height, int _frames);

    virtual void orbitControl();

    void    exit()  { bShouldExit = true; }
    bool    shouldExit() const { return bShouldExit; }

    // Console commands (see vera/ui/command.h). Any thread can push lines to commandQueue (ex: a console
    // thread or an McpServer); they run on the main thread at the start of every frame, before update().
    // Set autoProcessCommands to false to run them yourself with processCommands() (ex: under a lock).
    CommandList     commands;
    CommandQueue    commandQueue;
    bool            autoProcessCommands = true;
    size_t          processCommands(std::mutex* _mutex = nullptr) { return commandQueue.process(commands, _mutex); }

    int     year()  const { return getDate().x; }
    int     month() const { return getDate().y; }
    int     day()   const { return getDate().z; }
    
    int     hour()   const { return std::fmod( getDate().w * 0.000277778f, 24.0f); }
    int     minute() const { return std::fmod( getDate().w * 0.0166667f, 60.0f); }
    int     second() const { return std::fmod( getDate().w, 60.0f ); }
    float   millis() const { return getDate().w * 1000.0f; }

    float   cameraLat = 180.0f;
    float   cameraLon = 0.0f;

    double  width, height;

    float   mouseX, mouseY;
    float   movedX, movedY;
    float   pmouseX, pmouseY;
    int     mouseButton;
    bool    mouseIsPressed;
    bool    focused;

    double  time, deltaTime;
    int     frameCount;

protected:

    void        initApp(WindowProperties _properties);
    void        onSave();
    Fbo         m_framebuffer;
    std::string m_saveToPath = "";
    bool        m_exitAfterSave = false;

    // Multi-frame accumulation export (async, WASM-safe)
    struct ExportJob {
        int  exportWidth  = 0;
        int  exportHeight = 0;
        int  totalFrames  = 0;
        int  currentFrame = 0;
        bool active       = false;
        int  origWidth    = 0;
        int  origHeight   = 0;
    };
    ExportJob   m_exportJob;

    bool        bPostSetup = false;
    bool        bShouldExit = false;
    bool        bShouldResize = true;

    #if defined(__EMSCRIPTEN__)
    static EM_BOOL loop (double time, void* userData);
    #else
    static void loop(double _time, App* _app);
    #endif
};

}
