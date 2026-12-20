#ifndef OBOL_SOGLWEIGHTEDOIT_H
#define OBOL_SOGLWEIGHTEDOIT_H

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

/**
 * @file SoGLWeightedOit.h
 * @brief Shared per-context Weighted Blended OIT (McGuire & Bavoil 2013)
 *        render-target, fixed-function fragment shaders, and composite pass.
 *
 * Used by both SoGLRenderAction::WEIGHTED_BLENDED_OIT (scene-wide) and
 * SoCADAssembly / CadRendererGL (standalone CAD WBOIT when the render action
 * is not already driving a scene-wide WBOIT session).
 */

#include <Inventor/system/gl.h>
#include <cstdint>

struct SoGLContext;

enum class SoGLWeightedOitPass : int {
  None = 0,
  OpaqueOnly = 1,
  SinglePassMrt = 2,
  AccumOnly = 3,
  RevealOnly = 4
};

class SoGLWeightedOit {
public:
  struct SavedState {
    GLint drawFbo = 0;
    GLint readFbo = 0;
    bool hasBlit = false;
    GLint viewport[4] = {0, 0, 0, 0};
    GLboolean scissor = GL_FALSE;
    GLboolean blend = GL_FALSE;
    GLboolean depthMask = GL_TRUE;
    GLint blendSrc = GL_SRC_ALPHA;
    GLint blendDst = GL_ONE_MINUS_SRC_ALPHA;
    GLfloat clearColor[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    bool usedMsaa = false;
    bool active = false;
  };

  /** True when the context has the minimum GL capabilities for WBOIT
   *  (FBOs, float color textures, GLSL shaders, and VBOs). */
  static bool isSupported(const SoGLContext * glue);

  /** True when single-pass MRT WBOIT (glDrawBuffers + glBlendFunci) is
   *  available on @p glue. */
  static bool supportsSinglePass(const SoGLContext * glue);

  /** True when @p glue is backed by a known CPU software rasterizer. */
  static bool isSoftwareRenderer(const SoGLContext * glue);

  /** Begin a WBOIT session for the current viewport on @p glue.
   *  Resizes/creates per-context FBOs, saves GL state into @p saved, and
   *  copies the caller's depth buffer when @p copyOpaqueDepth is true.
   *  Returns false (without leaving dirty GL state) if setup fails. */
  static bool beginSession(const SoGLContext * glue,
                           bool copyOpaqueDepth,
                           SavedState & saved);

  /** Configure the FBO and blend state for single-pass MRT accumulation. */
  static void beginSinglePass(const SoGLContext * glue);

  /** Configure the FBO and blend state for two-pass accumulation (pass 1). */
  static void beginAccumPass(const SoGLContext * glue);

  /** Configure the FBO and blend state for two-pass revealage (pass 2). */
  static void beginRevealPass(const SoGLContext * glue);

  /** Bind the compatibility fixed-function WBOIT fragment shader for standard
   *  Inventor shapes, syncing active 2D texture and fog state.
   *  Returns false if the fixed-function shader could not be compiled. */
  static bool bindFixedFunctionShader(const SoGLContext * glue,
                                      SoGLWeightedOitPass pass,
                                      bool hasTexture2D);

  /** Unbind any active WBOIT shader program. */
  static void unbindShader(const SoGLContext * glue);

  /** Composite the accumulated WBOIT buffers onto @p saved.drawFbo and
   *  restore all GL state captured in @p saved. */
  static void compositeAndEndSession(const SoGLContext * glue,
                                     SavedState & saved);

  /** Restore all GL state captured in @p saved without compositing. */
  static void abortSession(const SoGLContext * glue,
                           SavedState & saved);
};

#endif // OBOL_SOGLWEIGHTEDOIT_H
