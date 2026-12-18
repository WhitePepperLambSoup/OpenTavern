// The OpenGL 3.3 functions the game uses, the same on the PC and on the Switch. Phones have OpenGL ES 3.0, which is nearly the same: what differs is here and in glProgram().
#pragma once
#ifdef _WIN32
#include <windows.h>
#endif
#ifdef __SWITCH__
#include <GL/glcorearb.h>                                        // the driver is linked in, its functions are asked for by name
#elif defined(__ANDROID__)
#include <GLES3/gl32.h>                                          // types only: nothing beyond 3.0 is called
#include <GLES2/gl2ext.h>
typedef PFNGLQUERYCOUNTEREXTPROC PFNGLQUERYCOUNTERPROC;
typedef PFNGLGETQUERYOBJECTUI64VEXTPROC PFNGLGETQUERYOBJECTUI64VPROC;
#define GL_TIMESTAMP GL_TIMESTAMP_EXT
inline void glDrawBuffer(GLenum b) { glDrawBuffers(1, &b); }
#define GL_PHONE 1
#elif defined(__APPLE__)                                         // iPhone and iPad: OpenGL ES 3.0 as on Android; the types of the function pointers are made below
#define GLES_SILENCE_DEPRECATION 1
#include <OpenGLES/ES3/gl.h>
#include <OpenGLES/ES3/glext.h>
#define GL_TIMESTAMP 0x8E28
#define GL_COMPRESSED_RGBA_S3TC_DXT1_EXT 0x83F1
#define GL_COMPRESSED_RGBA_S3TC_DXT3_EXT 0x83F2
#define GL_COMPRESSED_RGBA_S3TC_DXT5_EXT 0x83F3
inline void glDrawBuffer(GLenum b) { glDrawBuffers(1, &b); }
#define GL_PHONE 1
#else
#include <GL/gl.h>
#include <GL/glext.h>
#endif
#include <string>

using GetProc = void *(*)(const char *);
#define GLF(X) X(PFNGLCREATESHADERPROC, CreateShader) X(PFNGLSHADERSOURCEPROC, ShaderSource) X(PFNGLCOMPILESHADERPROC, CompileShader) X(PFNGLGETSHADERIVPROC, GetShaderiv) \
    X(PFNGLGETSHADERINFOLOGPROC, GetShaderInfoLog) X(PFNGLCREATEPROGRAMPROC, CreateProgram) X(PFNGLATTACHSHADERPROC, AttachShader) X(PFNGLLINKPROGRAMPROC, LinkProgram) \
    X(PFNGLGETPROGRAMIVPROC, GetProgramiv) X(PFNGLGETPROGRAMINFOLOGPROC, GetProgramInfoLog) X(PFNGLUSEPROGRAMPROC, UseProgram) X(PFNGLGETUNIFORMLOCATIONPROC, GetUniformLocation) \
    X(PFNGLUNIFORM1IPROC, Uniform1i) X(PFNGLUNIFORM1FPROC, Uniform1f) X(PFNGLUNIFORM2FPROC, Uniform2f) X(PFNGLUNIFORM3FPROC, Uniform3f) X(PFNGLUNIFORM4FPROC, Uniform4f) X(PFNGLUNIFORM1IVPROC, Uniform1iv) X(PFNGLUNIFORM3IPROC, Uniform3i) \
    X(PFNGLUNIFORMMATRIX4FVPROC, UniformMatrix4fv) X(PFNGLGENBUFFERSPROC, GenBuffers) X(PFNGLBINDBUFFERPROC, BindBuffer) X(PFNGLBUFFERDATAPROC, BufferData) \
    X(PFNGLBINDBUFFERRANGEPROC, BindBufferRange) X(PFNGLGETUNIFORMBLOCKINDEXPROC, GetUniformBlockIndex) X(PFNGLUNIFORMBLOCKBINDINGPROC, UniformBlockBinding) \
    X(PFNGLGENVERTEXARRAYSPROC, GenVertexArrays) X(PFNGLBINDVERTEXARRAYPROC, BindVertexArray) X(PFNGLENABLEVERTEXATTRIBARRAYPROC, EnableVertexAttribArray) \
    X(PFNGLVERTEXATTRIBPOINTERPROC, VertexAttribPointer) X(PFNGLVERTEXATTRIBIPOINTERPROC, VertexAttribIPointer) X(PFNGLCOMPRESSEDTEXIMAGE2DPROC, CompressedTexImage2D) \
    X(PFNGLUNIFORM3FVPROC, Uniform3fv) X(PFNGLUNIFORM2FVPROC, Uniform2fv) X(PFNGLUNIFORM4FVPROC, Uniform4fv) X(PFNGLGENFRAMEBUFFERSPROC, GenFramebuffers) X(PFNGLBINDFRAMEBUFFERPROC, BindFramebuffer) \
    X(PFNGLGENRENDERBUFFERSPROC, GenRenderbuffers) X(PFNGLBINDRENDERBUFFERPROC, BindRenderbuffer) X(PFNGLRENDERBUFFERSTORAGEPROC, RenderbufferStorage) X(PFNGLFRAMEBUFFERRENDERBUFFERPROC, FramebufferRenderbuffer) X(PFNGLBLITFRAMEBUFFERPROC, BlitFramebuffer) X(PFNGLMAPBUFFERRANGEPROC, MapBufferRange) X(PFNGLUNMAPBUFFERPROC, UnmapBuffer) \
    X(PFNGLFRAMEBUFFERTEXTURE2DPROC, FramebufferTexture2D) X(PFNGLCHECKFRAMEBUFFERSTATUSPROC, CheckFramebufferStatus) X(PFNGLGENERATEMIPMAPPROC, GenerateMipmap) X(PFNGLACTIVETEXTUREPROC, ActiveTexture) X(PFNGLCOMPRESSEDTEXIMAGE3DPROC, CompressedTexImage3D)
#ifdef __APPLE__
#define X(T, n) typedef decltype(&gl##n) T;
GLF(X)
#undef X
typedef decltype(&glGenQueries) PFNGLGENQUERIESPROC; typedef decltype(&glGetQueryObjectuiv) PFNGLGETQUERYOBJECTUIVPROC; typedef decltype(&glBeginQuery) PFNGLBEGINQUERYPROC; typedef decltype(&glEndQuery) PFNGLENDQUERYPROC;
typedef decltype(&glGetFramebufferAttachmentParameteriv) PFNGLGETFRAMEBUFFERATTACHMENTPARAMETERIVPROC;
typedef void (*PFNGLQUERYCOUNTERPROC)(GLuint, GLenum); typedef void (*PFNGLGETQUERYOBJECTUI64VPROC)(GLuint, GLenum, GLuint64 *);      // not there: no times for parts of a picture
#endif
#define X(T, n) extern T p##n;
GLF(X)
#undef X
// Not needed to play, may be missing.
#define GLMORE(X) X(PFNGLGENQUERIESPROC, GenQueries) X(PFNGLQUERYCOUNTERPROC, QueryCounter) X(PFNGLGETQUERYOBJECTUIVPROC, GetQueryObjectuiv) X(PFNGLGETQUERYOBJECTUI64VPROC, GetQueryObjectui64v) X(PFNGLBEGINQUERYPROC, BeginQuery) X(PFNGLENDQUERYPROC, EndQuery) X(PFNGLGETFRAMEBUFFERATTACHMENTPARAMETERIVPROC, GetFramebufferAttachmentParameteriv)
#define X(T, n) extern T p##n;
GLMORE(X)
#undef X
#ifdef __SWITCH__
#define GLBASE(X) X(PFNGLBINDTEXTUREPROC, BindTexture) X(PFNGLBLENDFUNCPROC, BlendFunc) X(PFNGLCLEARPROC, Clear) X(PFNGLCLEARCOLORPROC, ClearColor) X(PFNGLDEPTHFUNCPROC, DepthFunc) X(PFNGLDEPTHMASKPROC, DepthMask) X(PFNGLDISABLEPROC, Disable) X(PFNGLDRAWARRAYSPROC, DrawArrays) X(PFNGLDRAWBUFFERPROC, DrawBuffer) X(PFNGLDRAWELEMENTSPROC, DrawElements) X(PFNGLENABLEPROC, Enable) X(PFNGLGENTEXTURESPROC, GenTextures) X(PFNGLGETERRORPROC, GetError) X(PFNGLGETINTEGERVPROC, GetIntegerv) X(PFNGLGETSTRINGPROC, GetString) X(PFNGLPIXELSTOREIPROC, PixelStorei) X(PFNGLPOLYGONOFFSETPROC, PolygonOffset) X(PFNGLREADBUFFERPROC, ReadBuffer) X(PFNGLTEXIMAGE2DPROC, TexImage2D) X(PFNGLTEXPARAMETERIPROC, TexParameteri) X(PFNGLTEXSUBIMAGE2DPROC, TexSubImage2D) X(PFNGLVIEWPORTPROC, Viewport) X(PFNGLFLUSHPROC, Flush) X(PFNGLFINISHPROC, Finish) X(PFNGLSTENCILFUNCPROC, StencilFunc) X(PFNGLSTENCILOPPROC, StencilOp) X(PFNGLTEXPARAMETERFVPROC, TexParameterfv)
#define X(T, n) extern T q##n;
GLBASE(X)
#undef X
#define glBindTexture qBindTexture
#define glBlendFunc qBlendFunc
#define glClear qClear
#define glClearColor qClearColor
#define glDepthFunc qDepthFunc
#define glDepthMask qDepthMask
#define glDisable qDisable
#define glDrawArrays qDrawArrays
#define glDrawBuffer qDrawBuffer
#define glDrawElements qDrawElements
#define glEnable qEnable
#define glGenTextures qGenTextures
#define glGetError qGetError
#define glGetIntegerv qGetIntegerv
#define glGetString qGetString
#define glPixelStorei qPixelStorei
#define glPolygonOffset qPolygonOffset
#define glReadBuffer qReadBuffer
#define glTexImage2D qTexImage2D
#define glTexParameteri qTexParameteri
#define glTexSubImage2D qTexSubImage2D
#define glViewport qViewport
#define glFlush qFlush
#define glFinish qFinish
#define glStencilFunc qStencilFunc
#define glStencilOp qStencilOp
#define glTexParameterfv qTexParameterfv
#endif
bool glStart(GetProc gp, std::string &err);
extern unsigned glScreen;                                       // the framebuffer of the window: 0, except on iOS, where it is one of the program's own
unsigned glProgram(const char *v, const char *f, std::string &err);
