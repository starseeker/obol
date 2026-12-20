/**************************************************************************\
 * Copyright (c) Kongsberg Oil & Gas Technologies AS
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are
 * met:
 *
 * Redistributions of source code must retain the above copyright notice,
 * this list of conditions and the following disclaimer.
 *
 * Redistributions in binary form must reproduce the above copyright
 * notice, this list of conditions and the following disclaimer in the
 * documentation and/or other materials provided with the distribution.
 *
 * Neither the name of the copyright holder nor the names of its
 * contributors may be used to endorse or promote products derived from
 * this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
\**************************************************************************/

#include "rendering/SoGLWeightedOit.h"
#include "glue/glp.h"

#include <Inventor/misc/SoContextHandler.h>

#include <cstring>
#include <mutex>
#include <unordered_map>
#include <vector>

#ifndef GL_FRAMEBUFFER_EXT
#define GL_FRAMEBUFFER_EXT 0x8D40
#endif
#ifndef GL_RENDERBUFFER_EXT
#define GL_RENDERBUFFER_EXT 0x8D41
#endif
#ifndef GL_COLOR_ATTACHMENT0_EXT
#define GL_COLOR_ATTACHMENT0_EXT 0x8CE0
#endif
#ifndef GL_COLOR_ATTACHMENT1_EXT
#define GL_COLOR_ATTACHMENT1_EXT 0x8CE1
#endif
#ifndef GL_DEPTH_ATTACHMENT_EXT
#define GL_DEPTH_ATTACHMENT_EXT 0x8D00
#endif
#ifndef GL_STENCIL_ATTACHMENT_EXT
#define GL_STENCIL_ATTACHMENT_EXT 0x8D20
#endif
#ifndef GL_FRAMEBUFFER_COMPLETE_EXT
#define GL_FRAMEBUFFER_COMPLETE_EXT 0x8CD5
#endif
#ifndef GL_FRAMEBUFFER_BINDING_EXT
#define GL_FRAMEBUFFER_BINDING_EXT 0x8CA6
#endif
#ifndef GL_READ_FRAMEBUFFER
#define GL_READ_FRAMEBUFFER 0x8CA8
#endif
#ifndef GL_DRAW_FRAMEBUFFER
#define GL_DRAW_FRAMEBUFFER 0x8CA9
#endif
#ifndef GL_READ_FRAMEBUFFER_BINDING
#define GL_READ_FRAMEBUFFER_BINDING 0x8CAA
#endif
#ifndef GL_RGBA16F_ARB
#define GL_RGBA16F_ARB 0x881A
#endif
#ifndef GL_DEPTH_COMPONENT24
#define GL_DEPTH_COMPONENT24 0x81A6
#endif
#ifndef GL_DEPTH24_STENCIL8_EXT
#define GL_DEPTH24_STENCIL8_EXT 0x88F0
#endif
#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F
#endif

namespace {

const char * const kOitCompositeVS1 =
  "attribute vec3 a_pos;\n"
  "varying vec2 v_uv;\n"
  "void main() {\n"
  "    v_uv = a_pos.xy * 0.5 + vec2(0.5);\n"
  "    gl_Position = vec4(a_pos.xy, 0.0, 1.0);\n"
  "}\n";

const char * const kOitCompositeFS1 =
  "uniform sampler2D u_accum;\n"
  "uniform sampler2D u_reveal;\n"
  "varying vec2 v_uv;\n"
  "void main() {\n"
  "    float reveal = texture2D(u_reveal, v_uv).r;\n"
  "    if (reveal >= 0.9999) discard;\n"
  "    vec4 accum = texture2D(u_accum, v_uv);\n"
  "    vec3 avg = accum.rgb / max(accum.a, 1.0e-4);\n"
  "    gl_FragColor = vec4(avg, 1.0 - reveal);\n"
  "}\n";

const char * const kOitCompositeVS2 =
  "#version 140\n"
  "in vec3 a_pos;\n"
  "out vec2 v_uv;\n"
  "void main() {\n"
  "    v_uv = a_pos.xy * 0.5 + vec2(0.5);\n"
  "    gl_Position = vec4(a_pos.xy, 0.0, 1.0);\n"
  "}\n";

const char * const kOitCompositeFS2 =
  "#version 140\n"
  "uniform sampler2D u_accum;\n"
  "uniform sampler2D u_reveal;\n"
  "in vec2 v_uv;\n"
  "out vec4 fragColor;\n"
  "void main() {\n"
  "    float reveal = texture(u_reveal, v_uv).r;\n"
  "    if (reveal >= 0.9999) discard;\n"
  "    vec4 accum = texture(u_accum, v_uv);\n"
  "    vec3 avg = accum.rgb / max(accum.a, 1.0e-4);\n"
  "    fragColor = vec4(avg, 1.0 - reveal);\n"
  "}\n";

/* Fragment-only GLSL 1.10/1.20 shaders for fixed-function Inventor shapes.
 * Rely on the compatibility fixed-function vertex pipeline for gl_Color,
 * gl_TexCoord[0], gl_FogFragCoord, and user clip planes. */
const char * const kFixedWboitMrtFS =
  "uniform int u_hasTexture;\n"
  "uniform int u_texEnvMode;\n"
  "uniform sampler2D u_tex0;\n"
  "uniform int u_hasFog;\n"
  "uniform int u_fogMode;\n"
  "void main() {\n"
  "    vec4 base = gl_Color;\n"
  "    if (u_hasTexture != 0) {\n"
  "        vec4 tex = texture2D(u_tex0, gl_TexCoord[0].st);\n"
  "        if (u_texEnvMode == 1) {\n"
  "            base = tex;\n"
  "        } else if (u_texEnvMode == 2) {\n"
  "            base.rgb = mix(base.rgb, tex.rgb, tex.a);\n"
  "        } else {\n"
  "            base *= tex;\n"
  "        }\n"
  "    }\n"
  "    if (base.a <= 0.001) discard;\n"
  "    if (u_hasFog != 0) {\n"
  "        float z = abs(gl_FogFragCoord);\n"
  "        float f = 1.0;\n"
  "        if (u_fogMode == 0) {\n"
  "            f = clamp((gl_Fog.end - z) * gl_Fog.scale, 0.0, 1.0);\n"
  "        } else if (u_fogMode == 1) {\n"
  "            f = clamp(exp(-gl_Fog.density * z), 0.0, 1.0);\n"
  "        } else {\n"
  "            float d = gl_Fog.density * z;\n"
  "            f = clamp(exp(-d * d), 0.0, 1.0);\n"
  "        }\n"
  "        base.rgb = mix(gl_Fog.color.rgb, base.rgb, f);\n"
  "    }\n"
  "    float w = clamp(base.a * pow(max(1.0 - gl_FragCoord.z, 1.0e-3), 4.0) *\n"
  "                    1.0e3, 1.0e-2, 3.0e3);\n"
  "    gl_FragData[0] = vec4(base.rgb * base.a, base.a) * w;\n"
  "    gl_FragData[1] = vec4(base.a);\n"
  "}\n";

const char * const kFixedWboitTwoPassFS =
  "uniform int u_oitPass;\n"
  "uniform int u_hasTexture;\n"
  "uniform int u_texEnvMode;\n"
  "uniform sampler2D u_tex0;\n"
  "uniform int u_hasFog;\n"
  "uniform int u_fogMode;\n"
  "void main() {\n"
  "    vec4 base = gl_Color;\n"
  "    if (u_hasTexture != 0) {\n"
  "        vec4 tex = texture2D(u_tex0, gl_TexCoord[0].st);\n"
  "        if (u_texEnvMode == 1) {\n"
  "            base = tex;\n"
  "        } else if (u_texEnvMode == 2) {\n"
  "            base.rgb = mix(base.rgb, tex.rgb, tex.a);\n"
  "        } else {\n"
  "            base *= tex;\n"
  "        }\n"
  "    }\n"
  "    if (base.a <= 0.001) discard;\n"
  "    if (u_hasFog != 0) {\n"
  "        float z = abs(gl_FogFragCoord);\n"
  "        float f = 1.0;\n"
  "        if (u_fogMode == 0) {\n"
  "            f = clamp((gl_Fog.end - z) * gl_Fog.scale, 0.0, 1.0);\n"
  "        } else if (u_fogMode == 1) {\n"
  "            f = clamp(exp(-gl_Fog.density * z), 0.0, 1.0);\n"
  "        } else {\n"
  "            float d = gl_Fog.density * z;\n"
  "            f = clamp(exp(-d * d), 0.0, 1.0);\n"
  "        }\n"
  "        base.rgb = mix(gl_Fog.color.rgb, base.rgb, f);\n"
  "    }\n"
  "    if (u_oitPass == 3) {\n"
  "        float w = clamp(base.a * pow(max(1.0 - gl_FragCoord.z, 1.0e-3), 4.0) *\n"
  "                        1.0e3, 1.0e-2, 3.0e3);\n"
  "        gl_FragColor = vec4(base.rgb * base.a, base.a) * w;\n"
  "    } else {\n"
  "        gl_FragColor = vec4(base.a);\n"
  "    }\n"
  "}\n";

struct ContextOitResources {
  GLint width = 0;
  GLint height = 0;
  GLint msaaSamples = 0;
  bool activeMsaa = false;
  GLuint fbo = 0;
  GLuint revealFbo = 0;
  GLuint accumTex = 0;
  GLuint revealTex = 0;
  GLuint depthRb = 0;
  GLuint msaaFbo = 0;
  GLuint msaaRevealFbo = 0;
  GLuint msaaAccumRb = 0;
  GLuint msaaRevealRb = 0;
  GLuint msaaDepthRb = 0;
  GLuint quadVbo = 0;
  GLuint quadVao = 0;
  GLuint compositeProg = 0;
  GLuint fixedMrtProg = 0;
  GLuint fixedTwoPassProg = 0;
  bool shadersAttempted = false;
  bool fboFailed = false;
};

std::mutex gOitMutex;
std::unordered_map<uint32_t, ContextOitResources> gOitContexts;
std::once_flag gOitCallbackOnce;

GLuint compileShader(const SoGLContext * glue, GLenum type, const char * src)
{
  GLhandleARB h = glue->glCreateShaderObjectARB(type);
  if (!h) return 0;
  glue->glShaderSourceARB(h, 1, (const OBOL_GLchar **)&src, nullptr);
  glue->glCompileShaderARB(h);
  GLint ok = 0;
  glue->glGetObjectParameterivARB(h, GL_OBJECT_COMPILE_STATUS_ARB, &ok);
  if (!ok) {
    glue->glDeleteObjectARB(h);
    return 0;
  }
  return static_cast<GLuint>(h);
}

GLuint linkProgram(const SoGLContext * glue, GLuint vs, GLuint fs)
{
  GLhandleARB prog = glue->glCreateProgramObjectARB();
  if (!prog) return 0;
  if (vs) glue->glAttachObjectARB(prog, vs);
  if (fs) glue->glAttachObjectARB(prog, fs);
  if (vs && glue->glBindAttribLocationARB) {
    glue->glBindAttribLocationARB(
      prog, 0, reinterpret_cast<OBOL_GLchar *>(const_cast<char *>("a_pos")));
  }
  if (glue->glBindFragDataLocation) {
    glue->glBindFragDataLocation(
      prog, 0, reinterpret_cast<const OBOL_GLchar *>("fragColor"));
  }
  glue->glLinkProgramARB(prog);
  GLint ok = 0;
  glue->glGetObjectParameterivARB(prog, GL_OBJECT_LINK_STATUS_ARB, &ok);
  if (vs) glue->glDetachObjectARB(prog, vs);
  if (fs) glue->glDetachObjectARB(prog, fs);
  if (!ok) {
    glue->glDeleteObjectARB(prog);
    return 0;
  }
  return static_cast<GLuint>(prog);
}

void releaseMsaaResources(const SoGLContext * glue, ContextOitResources & res)
{
  if (glue) {
    if (res.msaaFbo && glue->glDeleteFramebuffers)
      glue->glDeleteFramebuffers(1, &res.msaaFbo);
    if (res.msaaRevealFbo && glue->glDeleteFramebuffers)
      glue->glDeleteFramebuffers(1, &res.msaaRevealFbo);
    if (res.msaaAccumRb && glue->glDeleteRenderbuffers)
      glue->glDeleteRenderbuffers(1, &res.msaaAccumRb);
    if (res.msaaRevealRb && glue->glDeleteRenderbuffers)
      glue->glDeleteRenderbuffers(1, &res.msaaRevealRb);
    if (res.msaaDepthRb && glue->glDeleteRenderbuffers)
      glue->glDeleteRenderbuffers(1, &res.msaaDepthRb);
  }
  res.msaaSamples = 0;
  res.activeMsaa = false;
  res.msaaFbo = 0;
  res.msaaRevealFbo = 0;
  res.msaaAccumRb = 0;
  res.msaaRevealRb = 0;
  res.msaaDepthRb = 0;
}

void releaseFboResources(const SoGLContext * glue, ContextOitResources & res)
{
  releaseMsaaResources(glue, res);
  if (glue) {
    if (res.fbo && glue->glDeleteFramebuffers)
      glue->glDeleteFramebuffers(1, &res.fbo);
    if (res.revealFbo && glue->glDeleteFramebuffers)
      glue->glDeleteFramebuffers(1, &res.revealFbo);
    if (res.accumTex && glue->glDeleteTextures)
      glue->glDeleteTextures(1, &res.accumTex);
    if (res.revealTex && glue->glDeleteTextures)
      glue->glDeleteTextures(1, &res.revealTex);
    if (res.depthRb && glue->glDeleteRenderbuffers)
      glue->glDeleteRenderbuffers(1, &res.depthRb);
    if (res.quadVbo && glue->glDeleteBuffers)
      glue->glDeleteBuffers(1, &res.quadVbo);
    if (res.quadVao && glue->glDeleteVertexArrays)
      glue->glDeleteVertexArrays(1, &res.quadVao);
  }
  res.width = 0;
  res.height = 0;
  res.fbo = 0;
  res.revealFbo = 0;
  res.accumTex = 0;
  res.revealTex = 0;
  res.depthRb = 0;
  res.quadVbo = 0;
  res.quadVao = 0;
}

void releaseContextOit(uint32_t contextId, void *)
{
  const SoGLContext * glue = SoGLContext_instance(static_cast<int>(contextId));
  std::lock_guard<std::mutex> lock(gOitMutex);
  auto it = gOitContexts.find(contextId);
  if (it == gOitContexts.end()) return;
  ContextOitResources & res = it->second;
  releaseFboResources(glue, res);
  if (glue && glue->glDeleteObjectARB) {
    if (res.compositeProg) glue->glDeleteObjectARB(res.compositeProg);
    if (res.fixedMrtProg) glue->glDeleteObjectARB(res.fixedMrtProg);
    if (res.fixedTwoPassProg) glue->glDeleteObjectARB(res.fixedTwoPassProg);
  }
  gOitContexts.erase(it);
}

ContextOitResources & getContextResources(uint32_t contextId)
{
  std::call_once(gOitCallbackOnce, []() {
    SoContextHandler::addContextDestructionCallback(releaseContextOit, nullptr);
  });
  return gOitContexts[contextId];
}

void ensureShaders(const SoGLContext * glue, ContextOitResources & res)
{
  if (res.shadersAttempted) return;
  res.shadersAttempted = true;

  const bool useGlsl140 =
    SoGLContext_glversion_matches_at_least(glue, 3, 0, 0) != 0 &&
    glue->glGenVertexArrays != nullptr &&
    glue->glBindVertexArray != nullptr;
  {
    GLuint vs = compileShader(
      glue, GL_VERTEX_SHADER_ARB,
      useGlsl140 ? kOitCompositeVS2 : kOitCompositeVS1);
    GLuint fs = compileShader(
      glue, GL_FRAGMENT_SHADER_ARB,
      useGlsl140 ? kOitCompositeFS2 : kOitCompositeFS1);
    if (vs && fs) res.compositeProg = linkProgram(glue, vs, fs);
    if (vs) glue->glDeleteObjectARB(vs);
    if (fs) glue->glDeleteObjectARB(fs);
  }
  if (SoGLWeightedOit::supportsSinglePass(glue)) {
    GLuint fs = compileShader(glue, GL_FRAGMENT_SHADER_ARB, kFixedWboitMrtFS);
    if (fs) {
      res.fixedMrtProg = linkProgram(glue, 0, fs);
      glue->glDeleteObjectARB(fs);
    }
  }
  {
    GLuint fs = compileShader(glue, GL_FRAGMENT_SHADER_ARB, kFixedWboitTwoPassFS);
    if (fs) {
      res.fixedTwoPassProg = linkProgram(glue, 0, fs);
      glue->glDeleteObjectARB(fs);
    }
  }
}

bool ensureFbos(const SoGLContext * glue, ContextOitResources & res,
                GLint width, GLint height)
{
  if (width <= 0 || height <= 0 || res.fboFailed) return false;
  ensureShaders(glue, res);
  if (!res.compositeProg) return false;

  if (res.width == width && res.height == height &&
      res.fbo != 0 && res.accumTex != 0 && res.revealTex != 0) {
    return true;
  }

  releaseFboResources(glue, res);

  GLint savedFbo = 0;
  GLint savedTex = 0;
  GLint savedArrayBuf = 0;
  GLint savedVao = 0;
  glue->glGetIntegerv(GL_FRAMEBUFFER_BINDING_EXT, &savedFbo);
  glue->glGetIntegerv(GL_TEXTURE_BINDING_2D, &savedTex);
  glue->glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &savedArrayBuf);
  const bool hasVao = (glue->glGenVertexArrays != nullptr &&
                       glue->glBindVertexArray != nullptr &&
                       glue->glDeleteVertexArrays != nullptr);
  if (hasVao) glue->glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &savedVao);

  const auto restoreBindings = [&]() {
    glue->glBindFramebuffer(GL_FRAMEBUFFER_EXT, static_cast<GLuint>(savedFbo));
    glue->glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(savedTex));
    glue->glBindBuffer(GL_ARRAY_BUFFER, static_cast<GLuint>(savedArrayBuf));
    if (hasVao) glue->glBindVertexArray(static_cast<GLuint>(savedVao));
  };

  res.width = width;
  res.height = height;

  glue->glGenTextures(1, &res.accumTex);
  glue->glBindTexture(GL_TEXTURE_2D, res.accumTex);
  glue->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
  glue->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  glue->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glue->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  glue->glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F_ARB, width, height, 0,
                     GL_RGBA, GL_FLOAT, nullptr);

  glue->glGenTextures(1, &res.revealTex);
  glue->glBindTexture(GL_TEXTURE_2D, res.revealTex);
  glue->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
  glue->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  glue->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glue->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  glue->glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0,
                     GL_RGBA, GL_UNSIGNED_BYTE, nullptr);

  // Match depth-stencil format when the default framebuffer has stencil bits
  // so glBlitFramebuffer(GL_DEPTH_BUFFER_BIT) succeeds across drivers.
  GLint stencilBits = 0;
  glue->glGetIntegerv(GL_STENCIL_BITS, &stencilBits);
  glue->glGenRenderbuffers(1, &res.depthRb);
  glue->glBindRenderbuffer(GL_RENDERBUFFER_EXT, res.depthRb);
  while (glue->glGetError() != GL_NO_ERROR) {}
  bool depthOk = false;
  if (stencilBits > 0) {
    glue->glRenderbufferStorage(GL_RENDERBUFFER_EXT, GL_DEPTH24_STENCIL8_EXT,
                                width, height);
    depthOk = (glue->glGetError() == GL_NO_ERROR);
  }
  if (!depthOk) {
    glue->glRenderbufferStorage(GL_RENDERBUFFER_EXT, GL_DEPTH_COMPONENT24,
                                width, height);
    depthOk = (glue->glGetError() == GL_NO_ERROR);
  }
  if (!depthOk) {
    glue->glRenderbufferStorage(GL_RENDERBUFFER_EXT, GL_DEPTH_COMPONENT,
                                width, height);
  }
  glue->glBindRenderbuffer(GL_RENDERBUFFER_EXT, 0);

  glue->glGenFramebuffers(1, &res.fbo);
  glue->glBindFramebuffer(GL_FRAMEBUFFER_EXT, res.fbo);
  glue->glFramebufferTexture2D(GL_FRAMEBUFFER_EXT, GL_COLOR_ATTACHMENT0_EXT,
                               GL_TEXTURE_2D, res.accumTex, 0);
  if (glue->glDrawBuffers != nullptr) {
    glue->glFramebufferTexture2D(GL_FRAMEBUFFER_EXT, GL_COLOR_ATTACHMENT1_EXT,
                                 GL_TEXTURE_2D, res.revealTex, 0);
  }
  glue->glFramebufferRenderbuffer(GL_FRAMEBUFFER_EXT, GL_DEPTH_ATTACHMENT_EXT,
                                  GL_RENDERBUFFER_EXT, res.depthRb);
  GLenum status = glue->glCheckFramebufferStatus(GL_FRAMEBUFFER_EXT);
  if (status != GL_FRAMEBUFFER_COMPLETE_EXT) {
    restoreBindings();
    releaseFboResources(glue, res);
    res.fboFailed = true;
    return false;
  }

  glue->glGenFramebuffers(1, &res.revealFbo);
  glue->glBindFramebuffer(GL_FRAMEBUFFER_EXT, res.revealFbo);
  glue->glFramebufferTexture2D(GL_FRAMEBUFFER_EXT, GL_COLOR_ATTACHMENT0_EXT,
                               GL_TEXTURE_2D, res.revealTex, 0);
  glue->glFramebufferRenderbuffer(GL_FRAMEBUFFER_EXT, GL_DEPTH_ATTACHMENT_EXT,
                                  GL_RENDERBUFFER_EXT, res.depthRb);
  status = glue->glCheckFramebufferStatus(GL_FRAMEBUFFER_EXT);
  if (status != GL_FRAMEBUFFER_COMPLETE_EXT) {
    restoreBindings();
    releaseFboResources(glue, res);
    res.fboFailed = true;
    return false;
  }

  static const float kFullscreenTri[9] = {
    -1.0f, -1.0f, 0.0f,
     3.0f, -1.0f, 0.0f,
    -1.0f,  3.0f, 0.0f
  };
  glue->glGenBuffers(1, &res.quadVbo);
  glue->glBindBuffer(GL_ARRAY_BUFFER, res.quadVbo);
  glue->glBufferData(GL_ARRAY_BUFFER, sizeof(kFullscreenTri),
                     kFullscreenTri, GL_STATIC_DRAW);
  if (hasVao) {
    glue->glGenVertexArrays(1, &res.quadVao);
    glue->glBindVertexArray(res.quadVao);
    glue->glVertexAttribPointerARB(0, 3, GL_FLOAT, GL_FALSE,
                                   3 * sizeof(float), nullptr);
    glue->glEnableVertexAttribArrayARB(0);
  }

  restoreBindings();
  return true;
}

bool ensureMsaaFbos(const SoGLContext * glue, ContextOitResources & res,
                    GLint width, GLint height, GLint samples)
{
  if (samples <= 0 || !glue->glRenderbufferStorageMultisample ||
      !glue->glBlitFramebuffer) {
    return false;
  }
  if (res.msaaFbo != 0 && res.msaaRevealFbo != 0 &&
      res.msaaSamples == samples &&
      res.width == width && res.height == height) {
    return true;
  }
  releaseMsaaResources(glue, res);

  GLint savedFbo = 0;
  glue->glGetIntegerv(GL_FRAMEBUFFER_BINDING_EXT, &savedFbo);
  GLint stencilBits = 0;
  glue->glGetIntegerv(GL_STENCIL_BITS, &stencilBits);

  glue->glGenRenderbuffers(1, &res.msaaAccumRb);
  glue->glBindRenderbuffer(GL_RENDERBUFFER_EXT, res.msaaAccumRb);
  glue->glRenderbufferStorageMultisample(
    GL_RENDERBUFFER_EXT, samples, GL_RGBA16F_ARB, width, height);

  glue->glGenRenderbuffers(1, &res.msaaRevealRb);
  glue->glBindRenderbuffer(GL_RENDERBUFFER_EXT, res.msaaRevealRb);
  glue->glRenderbufferStorageMultisample(
    GL_RENDERBUFFER_EXT, samples, GL_RGBA8, width, height);

  glue->glGenRenderbuffers(1, &res.msaaDepthRb);
  glue->glBindRenderbuffer(GL_RENDERBUFFER_EXT, res.msaaDepthRb);
  while (glue->glGetError() != GL_NO_ERROR) {}
  bool depthOk = false;
  if (stencilBits > 0) {
    glue->glRenderbufferStorageMultisample(
      GL_RENDERBUFFER_EXT, samples, GL_DEPTH24_STENCIL8_EXT, width, height);
    depthOk = (glue->glGetError() == GL_NO_ERROR);
  }
  if (!depthOk) {
    glue->glRenderbufferStorageMultisample(
      GL_RENDERBUFFER_EXT, samples, GL_DEPTH_COMPONENT24, width, height);
    depthOk = (glue->glGetError() == GL_NO_ERROR);
  }
  if (!depthOk) {
    glue->glRenderbufferStorageMultisample(
      GL_RENDERBUFFER_EXT, samples, GL_DEPTH_COMPONENT, width, height);
  }
  glue->glBindRenderbuffer(GL_RENDERBUFFER_EXT, 0);

  glue->glGenFramebuffers(1, &res.msaaFbo);
  glue->glBindFramebuffer(GL_FRAMEBUFFER_EXT, res.msaaFbo);
  glue->glFramebufferRenderbuffer(GL_FRAMEBUFFER_EXT, GL_COLOR_ATTACHMENT0_EXT,
                                  GL_RENDERBUFFER_EXT, res.msaaAccumRb);
  if (glue->glDrawBuffers != nullptr) {
    glue->glFramebufferRenderbuffer(
      GL_FRAMEBUFFER_EXT, GL_COLOR_ATTACHMENT1_EXT,
      GL_RENDERBUFFER_EXT, res.msaaRevealRb);
  }
  glue->glFramebufferRenderbuffer(GL_FRAMEBUFFER_EXT, GL_DEPTH_ATTACHMENT_EXT,
                                  GL_RENDERBUFFER_EXT, res.msaaDepthRb);
  GLenum status = glue->glCheckFramebufferStatus(GL_FRAMEBUFFER_EXT);
  if (status != GL_FRAMEBUFFER_COMPLETE_EXT) {
    glue->glBindFramebuffer(GL_FRAMEBUFFER_EXT, static_cast<GLuint>(savedFbo));
    releaseMsaaResources(glue, res);
    return false;
  }

  glue->glGenFramebuffers(1, &res.msaaRevealFbo);
  glue->glBindFramebuffer(GL_FRAMEBUFFER_EXT, res.msaaRevealFbo);
  glue->glFramebufferRenderbuffer(GL_FRAMEBUFFER_EXT, GL_COLOR_ATTACHMENT0_EXT,
                                  GL_RENDERBUFFER_EXT, res.msaaRevealRb);
  glue->glFramebufferRenderbuffer(GL_FRAMEBUFFER_EXT, GL_DEPTH_ATTACHMENT_EXT,
                                  GL_RENDERBUFFER_EXT, res.msaaDepthRb);
  status = glue->glCheckFramebufferStatus(GL_FRAMEBUFFER_EXT);
  glue->glBindFramebuffer(GL_FRAMEBUFFER_EXT, static_cast<GLuint>(savedFbo));
  if (status != GL_FRAMEBUFFER_COMPLETE_EXT) {
    releaseMsaaResources(glue, res);
    return false;
  }

  res.msaaSamples = samples;
  return true;
}

void restoreSavedState(const SoGLContext * glue,
                       SoGLWeightedOit::SavedState & saved)
{
  if (!saved.active || !glue) return;
  saved.active = false;
  if (saved.hasBlit && glue->glBindFramebuffer) {
    glue->glBindFramebuffer(GL_READ_FRAMEBUFFER,
                            static_cast<GLuint>(saved.readFbo));
    glue->glBindFramebuffer(GL_DRAW_FRAMEBUFFER,
                            static_cast<GLuint>(saved.drawFbo));
  } else if (glue->glBindFramebuffer) {
    glue->glBindFramebuffer(GL_FRAMEBUFFER_EXT,
                            static_cast<GLuint>(saved.drawFbo));
  }
  glue->glViewport(saved.viewport[0], saved.viewport[1],
                   saved.viewport[2], saved.viewport[3]);
  if (saved.scissor)
    glue->glEnable(GL_SCISSOR_TEST);
  else
    glue->glDisable(GL_SCISSOR_TEST);
  if (saved.blend)
    glue->glEnable(GL_BLEND);
  else
    glue->glDisable(GL_BLEND);
  glue->glBlendFunc(static_cast<GLenum>(saved.blendSrc),
                    static_cast<GLenum>(saved.blendDst));
  glue->glDepthMask(saved.depthMask);
  glue->glClearColor(saved.clearColor[0], saved.clearColor[1],
                     saved.clearColor[2], saved.clearColor[3]);
}

bool copyDepthViaPixels(const SoGLContext * glue,
                        GLuint destFbo,
                        const GLint viewport[4])
{
  if (!glue->glReadPixels || !glue->glDrawPixels ||
      !glue->glMatrixMode || !glue->glRasterPos2f) {
    return false;
  }
  const GLint width = viewport[2];
  const GLint height = viewport[3];
  std::vector<float> depthBuf(
    static_cast<size_t>(width) * static_cast<size_t>(height));
  while (glue->glGetError() != GL_NO_ERROR) {}
  glue->glReadPixels(viewport[0], viewport[1], width, height,
                     GL_DEPTH_COMPONENT, GL_FLOAT, depthBuf.data());
  if (glue->glGetError() != GL_NO_ERROR) return false;

  glue->glBindFramebuffer(GL_FRAMEBUFFER_EXT, destFbo);
  glue->glViewport(0, 0, width, height);
  glue->glDisable(GL_SCISSOR_TEST);
  const GLboolean depthTest = glue->glIsEnabled(GL_DEPTH_TEST);
  glue->glDisable(GL_DEPTH_TEST);
  glue->glDepthMask(GL_TRUE);
  glue->glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
  glue->glMatrixMode(GL_PROJECTION);
  glue->glPushMatrix();
  glue->glLoadIdentity();
  glue->glMatrixMode(GL_MODELVIEW);
  glue->glPushMatrix();
  glue->glLoadIdentity();
  glue->glRasterPos2f(-1.0f, -1.0f);
  glue->glDrawPixels(width, height, GL_DEPTH_COMPONENT, GL_FLOAT,
                     depthBuf.data());
  glue->glPopMatrix();
  glue->glMatrixMode(GL_PROJECTION);
  glue->glPopMatrix();
  glue->glMatrixMode(GL_MODELVIEW);
  glue->glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
  if (depthTest) glue->glEnable(GL_DEPTH_TEST);
  return true;
}

} // namespace

bool
SoGLWeightedOit::isSoftwareRenderer(const SoGLContext * glue)
{
  if (!glue || !glue->glGetString) return false;
  const char * renderer =
    reinterpret_cast<const char *>(glue->glGetString(GL_RENDERER));
  if (!renderer) return false;
  return (std::strstr(renderer, "llvmpipe") != nullptr ||
          std::strstr(renderer, "softpipe") != nullptr ||
          std::strstr(renderer, "swrast") != nullptr ||
          std::strstr(renderer, "Obol OSMesa") != nullptr ||
          std::strstr(renderer, "Mesa OffScreen") != nullptr ||
          std::strstr(renderer, "Software Rasterizer") != nullptr);
}

bool
SoGLWeightedOit::isSupported(const SoGLContext * glue)
{
  if (!glue) return false;
  return (glue->has_fbo != 0 &&
          glue->has_texture_float != 0 &&
          glue->glGenFramebuffers != nullptr &&
          glue->glBindFramebuffer != nullptr &&
          glue->glDeleteFramebuffers != nullptr &&
          glue->glFramebufferTexture2D != nullptr &&
          glue->glFramebufferRenderbuffer != nullptr &&
          glue->glCheckFramebufferStatus != nullptr &&
          glue->glGenRenderbuffers != nullptr &&
          glue->glBindRenderbuffer != nullptr &&
          glue->glRenderbufferStorage != nullptr &&
          glue->glDeleteRenderbuffers != nullptr &&
          glue->glGenBuffers != nullptr &&
          glue->glBindBuffer != nullptr &&
          glue->glBufferData != nullptr &&
          glue->glDeleteBuffers != nullptr &&
          glue->glCreateShaderObjectARB != nullptr &&
          glue->glShaderSourceARB != nullptr &&
          glue->glCompileShaderARB != nullptr &&
          glue->glCreateProgramObjectARB != nullptr &&
          glue->glAttachObjectARB != nullptr &&
          glue->glLinkProgramARB != nullptr &&
          glue->glUseProgramObjectARB != nullptr &&
          glue->glGetUniformLocationARB != nullptr &&
          glue->glUniform1iARB != nullptr &&
          glue->glVertexAttribPointerARB != nullptr &&
          glue->glEnableVertexAttribArrayARB != nullptr &&
          glue->glDisableVertexAttribArrayARB != nullptr);
}

bool
SoGLWeightedOit::supportsSinglePass(const SoGLContext * glue)
{
  return isSupported(glue) &&
         glue->glDrawBuffers != nullptr &&
         glue->glBlendFunci != nullptr;
}

bool
SoGLWeightedOit::beginSession(const SoGLContext * glue,
                              bool copyOpaqueDepth,
                              SavedState & saved)
{
  saved = SavedState();
  if (!isSupported(glue)) return false;

  GLint viewport[4] = {0, 0, 0, 0};
  glue->glGetIntegerv(GL_VIEWPORT, viewport);
  const GLint width = viewport[2];
  const GLint height = viewport[3];
  if (width <= 0 || height <= 0) return false;

  std::lock_guard<std::mutex> lock(gOitMutex);
  ContextOitResources & res = getContextResources(glue->contextid);
  if (!ensureFbos(glue, res, width, height)) return false;

  GLint srcSamples = 0;
  if (glue->glRenderbufferStorageMultisample && glue->glBlitFramebuffer) {
    glue->glGetIntegerv(GL_SAMPLES, &srcSamples);
  }
  const bool useMsaa =
    (srcSamples > 0) && ensureMsaaFbos(glue, res, width, height, srcSamples);
  res.activeMsaa = useMsaa;
  const GLuint targetFbo = useMsaa ? res.msaaFbo : res.fbo;

  saved.hasBlit = (glue->glBlitFramebuffer != nullptr);
  saved.usedMsaa = useMsaa;
  glue->glGetIntegerv(GL_FRAMEBUFFER_BINDING_EXT, &saved.drawFbo);
  if (saved.hasBlit) {
    glue->glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &saved.readFbo);
  }
  for (int i = 0; i < 4; ++i) saved.viewport[i] = viewport[i];
  saved.scissor = glue->glIsEnabled(GL_SCISSOR_TEST);
  saved.blend = glue->glIsEnabled(GL_BLEND);
  glue->glGetBooleanv(GL_DEPTH_WRITEMASK, &saved.depthMask);
  glue->glGetIntegerv(GL_BLEND_SRC, &saved.blendSrc);
  glue->glGetIntegerv(GL_BLEND_DST, &saved.blendDst);
  glue->glGetFloatv(GL_COLOR_CLEAR_VALUE, saved.clearColor);
  saved.active = true;

  if (!copyOpaqueDepth) {
    glue->glBindFramebuffer(GL_FRAMEBUFFER_EXT, targetFbo);
    glue->glViewport(0, 0, width, height);
    glue->glDisable(GL_SCISSOR_TEST);
    glue->glDepthMask(GL_TRUE);
    glue->glClear(GL_DEPTH_BUFFER_BIT);
  } else {
    bool depthCopied = false;
    if (saved.hasBlit) {
      while (glue->glGetError() != GL_NO_ERROR) {}
      glue->glBindFramebuffer(GL_READ_FRAMEBUFFER,
                              static_cast<GLuint>(saved.drawFbo));
      glue->glBindFramebuffer(GL_DRAW_FRAMEBUFFER, targetFbo);
      glue->glBlitFramebuffer(
        viewport[0], viewport[1], viewport[0] + width, viewport[1] + height,
        0, 0, width, height, GL_DEPTH_BUFFER_BIT, GL_NEAREST);
      depthCopied = (glue->glGetError() == GL_NO_ERROR);
    }
    if (!depthCopied && !useMsaa) {
      // Fallback for GL 2.0 / OSMesa or mismatched depth formats.
      glue->glBindFramebuffer(GL_FRAMEBUFFER_EXT,
                              static_cast<GLuint>(saved.drawFbo));
      depthCopied = copyDepthViaPixels(glue, targetFbo, viewport);
    }
    if (!depthCopied) {
      res.activeMsaa = false;
      restoreSavedState(glue, saved);
      return false;
    }
  }

  glue->glViewport(0, 0, width, height);
  glue->glDisable(GL_SCISSOR_TEST);
  glue->glDepthMask(GL_FALSE);
  glue->glEnable(GL_BLEND);
  return true;
}

void
SoGLWeightedOit::beginSinglePass(const SoGLContext * glue)
{
  std::lock_guard<std::mutex> lock(gOitMutex);
  ContextOitResources & res = getContextResources(glue->contextid);
  glue->glBindFramebuffer(GL_FRAMEBUFFER_EXT,
                          res.activeMsaa ? res.msaaFbo : res.fbo);
  const GLenum bufs[2] = {
    GL_COLOR_ATTACHMENT0_EXT,
    GL_COLOR_ATTACHMENT1_EXT
  };
  glue->glDrawBuffers(2, bufs);
  if (glue->glClearBufferfv) {
    static const GLfloat kZero[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    static const GLfloat kOne[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    glue->glClearBufferfv(GL_COLOR, 0, kZero);
    glue->glClearBufferfv(GL_COLOR, 1, kOne);
  } else {
    glue->glDrawBuffers(1, &bufs[0]);
    glue->glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    glue->glClear(GL_COLOR_BUFFER_BIT);
    glue->glDrawBuffers(1, &bufs[1]);
    glue->glClearColor(1.0f, 1.0f, 1.0f, 1.0f);
    glue->glClear(GL_COLOR_BUFFER_BIT);
    glue->glDrawBuffers(2, bufs);
  }
  glue->glDepthMask(GL_FALSE);
  glue->glEnable(GL_BLEND);
  glue->glBlendFunci(0, GL_ONE, GL_ONE);
  glue->glBlendFunci(1, GL_ZERO, GL_ONE_MINUS_SRC_COLOR);
}

void
SoGLWeightedOit::beginAccumPass(const SoGLContext * glue)
{
  std::lock_guard<std::mutex> lock(gOitMutex);
  ContextOitResources & res = getContextResources(glue->contextid);
  glue->glBindFramebuffer(GL_FRAMEBUFFER_EXT,
                          res.activeMsaa ? res.msaaFbo : res.fbo);
  if (glue->glDrawBuffers) {
    const GLenum b0 = GL_COLOR_ATTACHMENT0_EXT;
    glue->glDrawBuffers(1, &b0);
  }
  glue->glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
  glue->glClear(GL_COLOR_BUFFER_BIT);
  glue->glDepthMask(GL_FALSE);
  glue->glEnable(GL_BLEND);
  glue->glBlendFunc(GL_ONE, GL_ONE);
}

void
SoGLWeightedOit::beginRevealPass(const SoGLContext * glue)
{
  std::lock_guard<std::mutex> lock(gOitMutex);
  ContextOitResources & res = getContextResources(glue->contextid);
  glue->glBindFramebuffer(GL_FRAMEBUFFER_EXT,
                          res.activeMsaa ? res.msaaRevealFbo : res.revealFbo);
  if (glue->glDrawBuffers) {
    const GLenum b0 = GL_COLOR_ATTACHMENT0_EXT;
    glue->glDrawBuffers(1, &b0);
  }
  glue->glClearColor(1.0f, 1.0f, 1.0f, 1.0f);
  glue->glClear(GL_COLOR_BUFFER_BIT);
  glue->glDepthMask(GL_FALSE);
  glue->glEnable(GL_BLEND);
  glue->glBlendFunc(GL_ZERO, GL_ONE_MINUS_SRC_COLOR);
}

bool
SoGLWeightedOit::bindFixedFunctionShader(const SoGLContext * glue,
                                         SoGLWeightedOitPass pass,
                                         bool hasTexture2D)
{
  if (!glue) return false;
  GLuint prog = 0;
  {
    std::lock_guard<std::mutex> lock(gOitMutex);
    ContextOitResources & res = getContextResources(glue->contextid);
    ensureShaders(glue, res);
    prog = (pass == SoGLWeightedOitPass::SinglePassMrt)
             ? res.fixedMrtProg
             : res.fixedTwoPassProg;
  }
  if (!prog) return false;

  glue->glUseProgramObjectARB(prog);
  const GLint passLoc = glue->glGetUniformLocationARB(prog, "u_oitPass");
  if (passLoc >= 0) {
    glue->glUniform1iARB(passLoc, static_cast<GLint>(pass));
  }
  const GLint texLoc = glue->glGetUniformLocationARB(prog, "u_hasTexture");
  if (texLoc >= 0) {
    glue->glUniform1iARB(texLoc, hasTexture2D ? 1 : 0);
  }
  const GLint samplerLoc = glue->glGetUniformLocationARB(prog, "u_tex0");
  if (samplerLoc >= 0) {
    glue->glUniform1iARB(samplerLoc, 0);
  }
  if (hasTexture2D) {
    GLint envMode = GL_MODULATE;
    if (glue->glGetTexEnviv) {
      glue->glGetTexEnviv(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, &envMode);
    }
    int modeCode = 0;
    if (envMode == GL_REPLACE) modeCode = 1;
    else if (envMode == GL_DECAL) modeCode = 2;
    const GLint envLoc = glue->glGetUniformLocationARB(prog, "u_texEnvMode");
    if (envLoc >= 0) glue->glUniform1iARB(envLoc, modeCode);
  }
  const GLboolean fogEnabled = glue->glIsEnabled(GL_FOG);
  const GLint fogLoc = glue->glGetUniformLocationARB(prog, "u_hasFog");
  if (fogLoc >= 0) {
    glue->glUniform1iARB(fogLoc, fogEnabled ? 1 : 0);
  }
  if (fogEnabled) {
    GLint fogMode = GL_EXP;
    glue->glGetIntegerv(GL_FOG_MODE, &fogMode);
    int fogCode = 1;
    if (fogMode == GL_LINEAR) fogCode = 0;
    else if (fogMode == GL_EXP2) fogCode = 2;
    const GLint fogModeLoc = glue->glGetUniformLocationARB(prog, "u_fogMode");
    if (fogModeLoc >= 0) glue->glUniform1iARB(fogModeLoc, fogCode);
  }
  return true;
}

void
SoGLWeightedOit::unbindShader(const SoGLContext * glue)
{
  if (glue && glue->glUseProgramObjectARB) {
    glue->glUseProgramObjectARB(0);
  }
}

void
SoGLWeightedOit::compositeAndEndSession(const SoGLContext * glue,
                                        SavedState & saved)
{
  if (!saved.active || !glue) return;

  GLuint compositeProg = 0;
  GLuint accumTex = 0;
  GLuint revealTex = 0;
  GLuint quadVbo = 0;
  GLuint quadVao = 0;
  GLuint fbo = 0;
  GLuint revealFbo = 0;
  GLuint msaaFbo = 0;
  GLuint msaaRevealFbo = 0;
  GLint width = 0;
  GLint height = 0;
  {
    std::lock_guard<std::mutex> lock(gOitMutex);
    ContextOitResources & res = getContextResources(glue->contextid);
    compositeProg = res.compositeProg;
    accumTex = res.accumTex;
    revealTex = res.revealTex;
    quadVbo = res.quadVbo;
    quadVao = res.quadVao;
    fbo = res.fbo;
    revealFbo = res.revealFbo;
    msaaFbo = res.msaaFbo;
    msaaRevealFbo = res.msaaRevealFbo;
    width = res.width;
    height = res.height;
    res.activeMsaa = false;
  }

  if (saved.usedMsaa && msaaFbo && msaaRevealFbo && glue->glBlitFramebuffer) {
    // Resolve multisampled accum and reveal renderbuffers into the single-
    // sampled textures consumed by the composite shader.
    const GLenum b0 = GL_COLOR_ATTACHMENT0_EXT;
    glue->glDisable(GL_SCISSOR_TEST);
    glue->glBindFramebuffer(GL_READ_FRAMEBUFFER, msaaFbo);
    glue->glBindFramebuffer(GL_DRAW_FRAMEBUFFER, fbo);
    if (glue->glReadBuffer) glue->glReadBuffer(GL_COLOR_ATTACHMENT0_EXT);
    if (glue->glDrawBuffers) glue->glDrawBuffers(1, &b0);
    glue->glBlitFramebuffer(0, 0, width, height, 0, 0, width, height,
                            GL_COLOR_BUFFER_BIT, GL_NEAREST);

    glue->glBindFramebuffer(GL_READ_FRAMEBUFFER, msaaRevealFbo);
    glue->glBindFramebuffer(GL_DRAW_FRAMEBUFFER, revealFbo);
    if (glue->glReadBuffer) glue->glReadBuffer(GL_COLOR_ATTACHMENT0_EXT);
    if (glue->glDrawBuffers) glue->glDrawBuffers(1, &b0);
    glue->glBlitFramebuffer(0, 0, width, height, 0, 0, width, height,
                            GL_COLOR_BUFFER_BIT, GL_NEAREST);
  }

  if (compositeProg && accumTex && revealTex) {
    glue->glBindFramebuffer(GL_FRAMEBUFFER_EXT,
                            static_cast<GLuint>(saved.drawFbo));
    glue->glViewport(saved.viewport[0], saved.viewport[1],
                     saved.viewport[2], saved.viewport[3]);
    if (saved.scissor)
      glue->glEnable(GL_SCISSOR_TEST);
    else
      glue->glDisable(GL_SCISSOR_TEST);

    const GLboolean depthTestWasEnabled = glue->glIsEnabled(GL_DEPTH_TEST);
    const GLboolean cullWasEnabled = glue->glIsEnabled(GL_CULL_FACE);
    GLint savedActiveTex = GL_TEXTURE0;
    glue->glGetIntegerv(GL_ACTIVE_TEXTURE, &savedActiveTex);
    GLint savedTex0 = 0;
    GLint savedTex1 = 0;
    GLint savedArrayBuf = 0;
    GLint savedVao = 0;
    glue->glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &savedArrayBuf);
    if (quadVao && glue->glBindVertexArray) {
      glue->glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &savedVao);
    }
    if (glue->glActiveTexture) {
      glue->glActiveTexture(GL_TEXTURE0);
      glue->glGetIntegerv(GL_TEXTURE_BINDING_2D, &savedTex0);
      glue->glActiveTexture(GL_TEXTURE1);
      glue->glGetIntegerv(GL_TEXTURE_BINDING_2D, &savedTex1);
    } else {
      glue->glGetIntegerv(GL_TEXTURE_BINDING_2D, &savedTex0);
    }

    glue->glDisable(GL_DEPTH_TEST);
    glue->glDepthMask(GL_FALSE);
    glue->glDisable(GL_CULL_FACE);
    glue->glEnable(GL_BLEND);
    glue->glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    glue->glUseProgramObjectARB(compositeProg);
    if (glue->glActiveTexture) {
      glue->glActiveTexture(GL_TEXTURE0);
      glue->glBindTexture(GL_TEXTURE_2D, accumTex);
      glue->glActiveTexture(GL_TEXTURE1);
      glue->glBindTexture(GL_TEXTURE_2D, revealTex);
    } else {
      glue->glBindTexture(GL_TEXTURE_2D, accumTex);
    }
    const GLint accumLoc =
      glue->glGetUniformLocationARB(compositeProg, "u_accum");
    const GLint revealLoc =
      glue->glGetUniformLocationARB(compositeProg, "u_reveal");
    if (accumLoc >= 0) glue->glUniform1iARB(accumLoc, 0);
    if (revealLoc >= 0) glue->glUniform1iARB(revealLoc, 1);

    if (quadVao && glue->glBindVertexArray) {
      glue->glBindVertexArray(quadVao);
      glue->glDrawArrays(GL_TRIANGLES, 0, 3);
      glue->glBindVertexArray(static_cast<GLuint>(savedVao));
    } else {
      glue->glBindBuffer(GL_ARRAY_BUFFER, quadVbo);
      glue->glVertexAttribPointerARB(0, 3, GL_FLOAT, GL_FALSE,
                                     3 * sizeof(float), nullptr);
      glue->glEnableVertexAttribArrayARB(0);
      glue->glDrawArrays(GL_TRIANGLES, 0, 3);
      glue->glDisableVertexAttribArrayARB(0);
      glue->glBindBuffer(GL_ARRAY_BUFFER, static_cast<GLuint>(savedArrayBuf));
    }
    glue->glUseProgramObjectARB(0);

    if (glue->glActiveTexture) {
      glue->glActiveTexture(GL_TEXTURE1);
      glue->glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(savedTex1));
      glue->glActiveTexture(GL_TEXTURE0);
      glue->glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(savedTex0));
      glue->glActiveTexture(static_cast<GLenum>(savedActiveTex));
    } else {
      glue->glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(savedTex0));
    }
    if (depthTestWasEnabled) glue->glEnable(GL_DEPTH_TEST);
    if (cullWasEnabled) glue->glEnable(GL_CULL_FACE);
  }

  restoreSavedState(glue, saved);
}

void
SoGLWeightedOit::abortSession(const SoGLContext * glue, SavedState & saved)
{
  if (glue) {
    std::lock_guard<std::mutex> lock(gOitMutex);
    auto it = gOitContexts.find(glue->contextid);
    if (it != gOitContexts.end()) it->second.activeMsaa = false;
  }
  restoreSavedState(glue, saved);
}
