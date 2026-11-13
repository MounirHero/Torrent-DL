# ppweb b51: generates src/ppweb_webgl_ops.inc (C++) and js/webgl.js from one table, so the op numbers match.
# kinds: u enum/uint, i int, f float, b bool, o object id (uint), d data (ArrayBuffer / view / null), s string
SIMPLE = [  # name, GL function, arg kinds   (return: void)
 ('activeTexture','glActiveTexture','u'), ('attachShader','glAttachShader','oo'), ('bindBuffer','glBindBuffer','uo'),
 ('bindTexture','glBindTexture','uo'), ('blendColor','glBlendColor','ffff'), ('blendEquation','glBlendEquation','u'),
 ('blendEquationSeparate','glBlendEquationSeparate','uu'), ('blendFunc','glBlendFunc','uu'), ('blendFuncSeparate','glBlendFuncSeparate','uuuu'),
 ('clear','glClear','u'), ('clearColor','glClearColor','ffff'), ('clearDepth','glClearDepthf','f'), ('clearStencil','glClearStencil','i'),
 ('colorMask','glColorMask','bbbb'), ('compileShader','glCompileShader','o'), ('cullFace','glCullFace','u'), ('depthFunc','glDepthFunc','u'),
 ('depthMask','glDepthMask','b'), ('depthRange','glDepthRangef','ff'), ('detachShader','glDetachShader','oo'), ('disable','glDisable','u'),
 ('disableVertexAttribArray','glDisableVertexAttribArray','u'), ('drawArrays','glDrawArrays','uii'), ('enable','glEnable','u'),
 ('enableVertexAttribArray','glEnableVertexAttribArray','u'), ('finish','glFinish',''), ('flush','glFlush',''),
 ('framebufferRenderbuffer','glFramebufferRenderbuffer','uuuo'), ('framebufferTexture2D','glFramebufferTexture2D','uuuoi'), ('frontFace','glFrontFace','u'),
 ('generateMipmap','glGenerateMipmap','u'), ('hint','glHint','uu'), ('lineWidth','glLineWidth','f'), ('linkProgram','glLinkProgram','o'),
 ('polygonOffset','glPolygonOffset','ff'), ('renderbufferStorage','glRenderbufferStorage','uuii'), ('sampleCoverage','glSampleCoverage','fb'),
 ('scissor','glScissor','iiii'), ('stencilFunc','glStencilFunc','uiu'), ('stencilFuncSeparate','glStencilFuncSeparate','uuiu'), ('stencilMask','glStencilMask','u'),
 ('stencilMaskSeparate','glStencilMaskSeparate','uu'), ('stencilOp','glStencilOp','uuu'), ('stencilOpSeparate','glStencilOpSeparate','uuuu'),
 ('texParameterf','glTexParameterf','uuf'), ('texParameteri','glTexParameteri','uui'), ('uniform1f','glUniform1f','if'), ('uniform2f','glUniform2f','iff'),
 ('uniform3f','glUniform3f','ifff'), ('uniform4f','glUniform4f','iffff'), ('uniform1i','glUniform1i','ii'), ('uniform2i','glUniform2i','iii'),
 ('uniform3i','glUniform3i','iiii'), ('uniform4i','glUniform4i','iiiii'), ('useProgram','glUseProgram','o'), ('validateProgram','glValidateProgram','o'),
 ('vertexAttrib1f','glVertexAttrib1f','uf'), ('vertexAttrib2f','glVertexAttrib2f','uff'), ('vertexAttrib3f','glVertexAttrib3f','ufff'), ('vertexAttrib4f','glVertexAttrib4f','uffff'),
 ('viewport','glViewport','iiii'), ('pixelStorei_gl','glPixelStorei','ui'), ('copyTexImage2D','glCopyTexImage2D','uiuiiiii'), ('copyTexSubImage2D','glCopyTexSubImage2D','uiiiiiii'),
 ('drawArraysInstanced','glDrawArraysInstanced','uiii'), ('vertexAttribDivisor','glVertexAttribDivisor','uu'), ('bindVertexArray','glBindVertexArray','o'),
]
# ---- WebGL 2 (b52): the simple calls only a WebGL2RenderingContext has
SIMPLE2 = [
 ('blitFramebuffer','glBlitFramebuffer','iiiiiiiiuu'), ('renderbufferStorageMultisample','glRenderbufferStorageMultisample','uiuii'),
 ('framebufferTextureLayer','glFramebufferTextureLayer','uuoii'), ('texStorage2D','glTexStorage2D','uiuii'), ('texStorage3D','glTexStorage3D','uiuiii'),
 ('copyTexSubImage3D','glCopyTexSubImage3D','uiiiiiiii'), ('vertexAttribI4i','glVertexAttribI4i','uiiii'), ('vertexAttribI4ui','glVertexAttribI4ui','uuuuu'),
 ('uniform1ui','glUniform1ui','iu'), ('uniform2ui','glUniform2ui','iuu'), ('uniform3ui','glUniform3ui','iuuu'), ('uniform4ui','glUniform4ui','iuuuu'),
 ('bindBufferBase','glBindBufferBase','uuo'), ('bindBufferRange','glBindBufferRange','uuoii'), ('uniformBlockBinding','glUniformBlockBinding','ouu'),
 ('bindSampler','glBindSampler','uo'), ('samplerParameteri','glSamplerParameteri','oui'), ('samplerParameterf','glSamplerParameterf','ouf'),
 ('beginQuery','glBeginQuery','uo'), ('endQuery','glEndQuery','u'), ('bindTransformFeedback','glBindTransformFeedback','uo'),
 ('beginTransformFeedback','glBeginTransformFeedback','u'), ('endTransformFeedback','glEndTransformFeedback',''),
 ('pauseTransformFeedback','glPauseTransformFeedback',''), ('resumeTransformFeedback','glResumeTransformFeedback',''),
 ('copyBufferSubData','glCopyBufferSubData','uuiii'), ('clearBufferfi','glClearBufferfi','uifi'),
]
SPECIAL2 = ['createSampler','deleteSampler','createQuery','deleteQuery','createTransformFeedback','deleteTransformFeedback',
 'getUniformBlockIndex','getActiveUniformBlockParameter','getActiveUniformBlockName','getUniformIndices','getActiveUniforms','drawBuffers',
 'clearBufferv','texImage3D','texSubImage3D','getBufferSubData','vertexAttribIPointer','drawRangeElements','getFragDataLocation',
 'getIndexedParameter','getQueryParameter','getSamplerParameter','getInternalformatParameter','transformFeedbackVaryings',
 'getTransformFeedbackVarying','uniformMatrixNMv','uniformuiv','vertexAttribIv','fenceSync','clientWaitSync','deleteSync','getSyncParameter','readBuffer']
SPECIAL = ['create', 'createBuffer','createTexture','createProgram','createShader','createFramebuffer','createRenderbuffer','createVertexArray',
 'deleteBuffer','deleteTexture','deleteProgram','deleteShader','deleteFramebuffer','deleteRenderbuffer','deleteVertexArray',
 'bindFramebuffer','bindRenderbuffer','bufferData','bufferSubData','shaderSource','getShaderParameter','getProgramParameter','getShaderInfoLog',
 'getProgramInfoLog','getShaderSource','getUniformLocation','getAttribLocation','bindAttribLocation','getActiveAttrib','getActiveUniform',
 'uniformv','uniformMatrixv','vertexAttribPointer','drawElements','drawElementsInstanced','texImage2D','texSubImage2D','texImageSource','readPixels','getParameter',
 'getError','isEnabled','checkFramebufferStatus','getBufferParameter','getTexParameter','getVertexAttrib','getRenderbufferParameter','getFramebufferAttachmentParameter',
 'resize','compressedTexImage2D','vertexAttribv','getShaderPrecisionFormat','isObject','free']
OPS = [s[0] for s in SIMPLE] + SPECIAL + [s[0] for s in SIMPLE2] + SPECIAL2
assert len(set(OPS)) == len(OPS)
# ---- C++: the switch cases of the simple ops
cast = {'u':'(GLenum)U(%d)','i':'(GLint)I(%d)','f':'(GLfloat)F(%d)','b':'(GLboolean)(B(%d)?1:0)','o':'(GLuint)U(%d)'}
c = ['// generated by gen_webgl.py - do not edit (the op numbers match js/webgl.js)']
c.append('enum { ' + ', '.join('OP_%s = %d' % (n, i) for i, n in enumerate(OPS)) + ' };')
c.append('#define PPGL_SIMPLE_CASES \\')
for i, (n, fn, k) in enumerate(SIMPLE + SIMPLE2):
    args = ', '.join(cast[ch] % (j + 2) for j, ch in enumerate(k))
    c.append('    case OP_%s: %s(%s); break; \\' % (n, fn, args))
c.append('')
open('/home/claude/src46/tools/ppweb/src/ppweb_webgl_ops.inc','w').write('\n'.join(c) + '\n')
import json, os
os.makedirs('/tmp/gen', exist_ok=True)
idl = json.load(open(os.environ.get('WEBGL_IDL', '/tmp/bench/webgl2_idl.json')))   # the constants of the WebGL 2 IDL (lib.dom.d.ts)
glc2 = {k: int(v, 16) if v.startswith('0x') else int(v) for k, v in idl['w1'] + idl['w2']}   # every IDL constant (the old GLC table missed some, e.g. RGBA8)
open('/tmp/gen/ops.js','w').write('const OPN = ' + json.dumps({n: i for i, n in enumerate(OPS)}) + ';\nconst SIMPLE = ' + json.dumps([s[0] for s in SIMPLE]) +
    ';\nconst SIMPLE2 = ' + json.dumps([s[0] for s in SIMPLE2]) + ';\nconst GLC2 = ' + json.dumps(glc2, sort_keys=True) + ';\n')
print(len(SIMPLE), 'simple', len(SPECIAL), 'special |', len(SIMPLE2), 'simple webgl2', len(SPECIAL2), 'special webgl2 |', len(glc2), 'webgl2 constants')
