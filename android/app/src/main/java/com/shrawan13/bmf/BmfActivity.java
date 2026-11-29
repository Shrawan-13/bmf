package com.shrawan13.bmf;

import org.libsdl.app.SDLActivity;

/**
 * SDL3 is linked statically into libmain.so, so the default SDLActivity's
 * attempt to load a separate libSDL3.so must be overridden.
 */
public class BmfActivity extends SDLActivity {
    @Override
    protected String[] getLibraries() {
        return new String[] { "main" };
    }
}
