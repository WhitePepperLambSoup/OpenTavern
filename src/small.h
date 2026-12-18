// The world drawn into a smaller picture and stretched, for graphics chips that need it. The interface on top stays sharp.
#pragma once
#include "gl.h"

double nowMs();

struct Small {
    float scale = 1;                                            // of width and height; 1: straight to the window
    unsigned fbo = 0, rb[2] = {};
    int w = 0, h = 0;
    double took = 0;                                            // ms spent on the way to the window, the wait for it included
    void target(int W, int H) { pBindFramebuffer(GL_FRAMEBUFFER, w ? fbo : glScreen); glViewport(0, 0, w ? w : W, w ? h : H); }
    struct Use {
        Small &s; int W, H;
        Use(Small &q, int a, int b) : s(q), W(a), H(b) {
            int w = s.scale < 1 ? (int)(W * s.scale) : 0, h = w ? (int)(H * s.scale) : 0;
            if (w != s.w || h != s.h) {
                if (!s.fbo) { pGenFramebuffers(1, &s.fbo); pGenRenderbuffers(2, s.rb); }
                s.w = w; s.h = h;
                if (w) {
                    pBindRenderbuffer(GL_RENDERBUFFER, s.rb[0]); pRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, w, h);
                    pBindRenderbuffer(GL_RENDERBUFFER, s.rb[1]); pRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, w, h);
                    pBindFramebuffer(GL_FRAMEBUFFER, s.fbo);
                    pFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, s.rb[0]);
                    pFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, s.rb[1]);
                    if (pCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) { s.w = s.h = 0; s.scale = 1; }
                }
            }
            s.target(W, H);
        }
        ~Use() {
            if (!s.w) return;
            const double t = nowMs();
            pBindFramebuffer(GL_READ_FRAMEBUFFER, s.fbo); pBindFramebuffer(GL_DRAW_FRAMEBUFFER, glScreen);
            pBlitFramebuffer(0, 0, s.w, s.h, 0, 0, W, H, GL_COLOR_BUFFER_BIT, GL_LINEAR);
#ifdef GL_PHONE
            const GLenum rest[] = {GL_COLOR_ATTACHMENT0, GL_DEPTH_STENCIL_ATTACHMENT};
            glInvalidateFramebuffer(GL_READ_FRAMEBUFFER, 2, rest);       // nobody needs it any more: the chip need not write it out
#endif
            pBindFramebuffer(GL_FRAMEBUFFER, glScreen);
            glViewport(0, 0, W, H);
            s.took += nowMs() - t;
        }
    };
};
