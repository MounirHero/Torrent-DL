// ppweb: WebGL 1 + WebGL 2 (b52) - generated header (consts + op numbers) by gen_webgl.py, then the contexts. The drawing
// is ppweb_webgl.cpp on the console's OpenGL; the frame becomes the canvas picture after each layout.
(function () {
const GLC = {"ACTIVE_ATTRIBUTES": 35721, "ACTIVE_ATTRIBUTE_MAX_LENGTH": 35722, "ACTIVE_TEXTURE": 34016, "ACTIVE_UNIFORMS": 35718, "ACTIVE_UNIFORM_MAX_LENGTH": 35719, "ALIASED_LINE_WIDTH_RANGE": 33902, "ALIASED_POINT_SIZE_RANGE": 33901, "ALPHA": 6406, "ALPHA_BITS": 3413, "ALWAYS": 519, "ARRAY_BUFFER": 34962, "ARRAY_BUFFER_BINDING": 34964, "ATTACHED_SHADERS": 35717, "BACK": 1029, "BLEND": 3042, "BLEND_COLOR": 32773, "BLEND_DST_ALPHA": 32970, "BLEND_DST_RGB": 32968, "BLEND_EQUATION": 32777, "BLEND_EQUATION_ALPHA": 34877, "BLEND_EQUATION_RGB": 32777, "BLEND_SRC_ALPHA": 32971, "BLEND_SRC_RGB": 32969, "BLUE_BITS": 3412, "BOOL": 35670, "BOOL_VEC2": 35671, "BOOL_VEC3": 35672, "BOOL_VEC4": 35673, "BROWSER_DEFAULT_WEBGL": 37444, "BUFFER_SIZE": 34660, "BUFFER_USAGE": 34661, "BYTE": 5120, "CCW": 2305, "CLAMP_TO_EDGE": 33071, "COLOR_ATTACHMENT0": 36064, "COLOR_BUFFER_BIT": 16384, "COLOR_CLEAR_VALUE": 3106, "COLOR_WRITEMASK": 3107, "COMPILE_STATUS": 35713, "COMPRESSED_TEXTURE_FORMATS": 34467, "CONSTANT_ALPHA": 32771, "CONSTANT_COLOR": 32769, "CONTEXT_LOST_WEBGL": 37442, "CULL_FACE": 2884, "CULL_FACE_MODE": 2885, "CURRENT_PROGRAM": 35725, "CURRENT_VERTEX_ATTRIB": 34342, "CW": 2304, "DECR": 7683, "DECR_WRAP": 34056, "DELETE_STATUS": 35712, "DEPTH_ATTACHMENT": 36096, "DEPTH_BITS": 3414, "DEPTH_BUFFER_BIT": 256, "DEPTH_CLEAR_VALUE": 2931, "DEPTH_COMPONENT": 6402, "DEPTH_COMPONENT16": 33189, "DEPTH_FUNC": 2932, "DEPTH_RANGE": 2928, "DEPTH_STENCIL": 34041, "DEPTH_STENCIL_ATTACHMENT": 33306, "DEPTH_TEST": 2929, "DEPTH_WRITEMASK": 2930, "DITHER": 3024, "DONT_CARE": 4352, "DST_ALPHA": 772, "DST_COLOR": 774, "DYNAMIC_DRAW": 35048, "ELEMENT_ARRAY_BUFFER": 34963, "ELEMENT_ARRAY_BUFFER_BINDING": 34965, "EQUAL": 514, "EXTENSIONS": 7939, "FALSE": 0, "FASTEST": 4353, "FIXED": 5132, "FLOAT": 5126, "FLOAT_MAT2": 35674, "FLOAT_MAT3": 35675, "FLOAT_MAT4": 35676, "FLOAT_VEC2": 35664, "FLOAT_VEC3": 35665, "FLOAT_VEC4": 35666, "FRAGMENT_SHADER": 35632, "FRAMEBUFFER": 36160, "FRAMEBUFFER_ATTACHMENT_OBJECT_NAME": 36049, "FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE": 36048, "FRAMEBUFFER_ATTACHMENT_TEXTURE_CUBE_MAP_FACE": 36051, "FRAMEBUFFER_ATTACHMENT_TEXTURE_LEVEL": 36050, "FRAMEBUFFER_BINDING": 36006, "FRAMEBUFFER_COMPLETE": 36053, "FRAMEBUFFER_INCOMPLETE_ATTACHMENT": 36054, "FRAMEBUFFER_INCOMPLETE_DIMENSIONS": 36057, "FRAMEBUFFER_INCOMPLETE_MISSING_ATTACHMENT": 36055, "FRAMEBUFFER_UNSUPPORTED": 36061, "FRONT": 1028, "FRONT_AND_BACK": 1032, "FRONT_FACE": 2886, "FUNC_ADD": 32774, "FUNC_REVERSE_SUBTRACT": 32779, "FUNC_SUBTRACT": 32778, "GENERATE_MIPMAP_HINT": 33170, "GEQUAL": 518, "GLES_PROTOTYPES": 1, "GREATER": 516, "GREEN_BITS": 3411, "HIGH_FLOAT": 36338, "HIGH_INT": 36341, "IMPLEMENTATION_COLOR_READ_FORMAT": 35739, "IMPLEMENTATION_COLOR_READ_TYPE": 35738, "INCR": 7682, "INCR_WRAP": 34055, "INFO_LOG_LENGTH": 35716, "INT": 5124, "INT_VEC2": 35667, "INT_VEC3": 35668, "INT_VEC4": 35669, "INVALID_ENUM": 1280, "INVALID_FRAMEBUFFER_OPERATION": 1286, "INVALID_OPERATION": 1282, "INVALID_VALUE": 1281, "INVERT": 5386, "KEEP": 7680, "LEQUAL": 515, "LESS": 513, "LINEAR": 9729, "LINEAR_MIPMAP_LINEAR": 9987, "LINEAR_MIPMAP_NEAREST": 9985, "LINES": 1, "LINE_LOOP": 2, "LINE_STRIP": 3, "LINE_WIDTH": 2849, "LINK_STATUS": 35714, "LOW_FLOAT": 36336, "LOW_INT": 36339, "LUMINANCE": 6409, "LUMINANCE_ALPHA": 6410, "MAX_COMBINED_TEXTURE_IMAGE_UNITS": 35661, "MAX_CUBE_MAP_TEXTURE_SIZE": 34076, "MAX_FRAGMENT_UNIFORM_VECTORS": 36349, "MAX_RENDERBUFFER_SIZE": 34024, "MAX_TEXTURE_IMAGE_UNITS": 34930, "MAX_TEXTURE_SIZE": 3379, "MAX_VARYING_VECTORS": 36348, "MAX_VERTEX_ATTRIBS": 34921, "MAX_VERTEX_TEXTURE_IMAGE_UNITS": 35660, "MAX_VERTEX_UNIFORM_VECTORS": 36347, "MAX_VIEWPORT_DIMS": 3386, "MEDIUM_FLOAT": 36337, "MEDIUM_INT": 36340, "MIRRORED_REPEAT": 33648, "NEAREST": 9728, "NEAREST_MIPMAP_LINEAR": 9986, "NEAREST_MIPMAP_NEAREST": 9984, "NEVER": 512, "NICEST": 4354, "NONE": 0, "NOTEQUAL": 517, "NO_ERROR": 0, "NUM_COMPRESSED_TEXTURE_FORMATS": 34466, "NUM_SHADER_BINARY_FORMATS": 36345, "ONE": 1, "ONE_MINUS_CONSTANT_ALPHA": 32772, "ONE_MINUS_CONSTANT_COLOR": 32770, "ONE_MINUS_DST_ALPHA": 773, "ONE_MINUS_DST_COLOR": 775, "ONE_MINUS_SRC_ALPHA": 771, "ONE_MINUS_SRC_COLOR": 769, "OUT_OF_MEMORY": 1285, "PACK_ALIGNMENT": 3333, "POINTS": 0, "POLYGON_OFFSET_FACTOR": 32824, "POLYGON_OFFSET_FILL": 32823, "POLYGON_OFFSET_UNITS": 10752, "RED_BITS": 3410, "RENDERBUFFER": 36161, "RENDERBUFFER_ALPHA_SIZE": 36179, "RENDERBUFFER_BINDING": 36007, "RENDERBUFFER_BLUE_SIZE": 36178, "RENDERBUFFER_DEPTH_SIZE": 36180, "RENDERBUFFER_GREEN_SIZE": 36177, "RENDERBUFFER_HEIGHT": 36163, "RENDERBUFFER_INTERNAL_FORMAT": 36164, "RENDERBUFFER_RED_SIZE": 36176, "RENDERBUFFER_STENCIL_SIZE": 36181, "RENDERBUFFER_WIDTH": 36162, "RENDERER": 7937, "REPEAT": 10497, "REPLACE": 7681, "RGB": 6407, "RGB565": 36194, "RGB5_A1": 32855, "RGBA": 6408, "RGBA4": 32854, "SAMPLER_2D": 35678, "SAMPLER_CUBE": 35680, "SAMPLES": 32937, "SAMPLE_ALPHA_TO_COVERAGE": 32926, "SAMPLE_BUFFERS": 32936, "SAMPLE_COVERAGE": 32928, "SAMPLE_COVERAGE_INVERT": 32939, "SAMPLE_COVERAGE_VALUE": 32938, "SCISSOR_BOX": 3088, "SCISSOR_TEST": 3089, "SHADER_BINARY_FORMATS": 36344, "SHADER_COMPILER": 36346, "SHADER_SOURCE_LENGTH": 35720, "SHADER_TYPE": 35663, "SHADING_LANGUAGE_VERSION": 35724, "SHORT": 5122, "SRC_ALPHA": 770, "SRC_ALPHA_SATURATE": 776, "SRC_COLOR": 768, "STATIC_DRAW": 35044, "STENCIL_ATTACHMENT": 36128, "STENCIL_BACK_FAIL": 34817, "STENCIL_BACK_FUNC": 34816, "STENCIL_BACK_PASS_DEPTH_FAIL": 34818, "STENCIL_BACK_PASS_DEPTH_PASS": 34819, "STENCIL_BACK_REF": 36003, "STENCIL_BACK_VALUE_MASK": 36004, "STENCIL_BACK_WRITEMASK": 36005, "STENCIL_BITS": 3415, "STENCIL_BUFFER_BIT": 1024, "STENCIL_CLEAR_VALUE": 2961, "STENCIL_FAIL": 2964, "STENCIL_FUNC": 2962, "STENCIL_INDEX8": 36168, "STENCIL_PASS_DEPTH_FAIL": 2965, "STENCIL_PASS_DEPTH_PASS": 2966, "STENCIL_REF": 2967, "STENCIL_TEST": 2960, "STENCIL_VALUE_MASK": 2963, "STENCIL_WRITEMASK": 2968, "STREAM_DRAW": 35040, "SUBPIXEL_BITS": 3408, "TEXTURE": 5890, "TEXTURE0": 33984, "TEXTURE1": 33985, "TEXTURE10": 33994, "TEXTURE11": 33995, "TEXTURE12": 33996, "TEXTURE13": 33997, "TEXTURE14": 33998, "TEXTURE15": 33999, "TEXTURE16": 34000, "TEXTURE17": 34001, "TEXTURE18": 34002, "TEXTURE19": 34003, "TEXTURE2": 33986, "TEXTURE20": 34004, "TEXTURE21": 34005, "TEXTURE22": 34006, "TEXTURE23": 34007, "TEXTURE24": 34008, "TEXTURE25": 34009, "TEXTURE26": 34010, "TEXTURE27": 34011, "TEXTURE28": 34012, "TEXTURE29": 34013, "TEXTURE3": 33987, "TEXTURE30": 34014, "TEXTURE31": 34015, "TEXTURE4": 33988, "TEXTURE5": 33989, "TEXTURE6": 33990, "TEXTURE7": 33991, "TEXTURE8": 33992, "TEXTURE9": 33993, "TEXTURE_2D": 3553, "TEXTURE_BINDING_2D": 32873, "TEXTURE_BINDING_CUBE_MAP": 34068, "TEXTURE_CUBE_MAP": 34067, "TEXTURE_CUBE_MAP_NEGATIVE_X": 34070, "TEXTURE_CUBE_MAP_NEGATIVE_Y": 34072, "TEXTURE_CUBE_MAP_NEGATIVE_Z": 34074, "TEXTURE_CUBE_MAP_POSITIVE_X": 34069, "TEXTURE_CUBE_MAP_POSITIVE_Y": 34071, "TEXTURE_CUBE_MAP_POSITIVE_Z": 34073, "TEXTURE_MAG_FILTER": 10240, "TEXTURE_MIN_FILTER": 10241, "TEXTURE_WRAP_S": 10242, "TEXTURE_WRAP_T": 10243, "TRIANGLES": 4, "TRIANGLE_FAN": 6, "TRIANGLE_STRIP": 5, "TRUE": 1, "UNPACK_ALIGNMENT": 3317, "UNPACK_COLORSPACE_CONVERSION_WEBGL": 37443, "UNPACK_FLIP_Y_WEBGL": 37440, "UNPACK_PREMULTIPLY_ALPHA_WEBGL": 37441, "UNSIGNED_BYTE": 5121, "UNSIGNED_INT": 5125, "UNSIGNED_SHORT": 5123, "UNSIGNED_SHORT_4_4_4_4": 32819, "UNSIGNED_SHORT_5_5_5_1": 32820, "UNSIGNED_SHORT_5_6_5": 33635, "VALIDATE_STATUS": 35715, "VENDOR": 7936, "VERSION": 7938, "VERTEX_ATTRIB_ARRAY_BUFFER_BINDING": 34975, "VERTEX_ATTRIB_ARRAY_ENABLED": 34338, "VERTEX_ATTRIB_ARRAY_NORMALIZED": 34922, "VERTEX_ATTRIB_ARRAY_POINTER": 34373, "VERTEX_ATTRIB_ARRAY_SIZE": 34339, "VERTEX_ATTRIB_ARRAY_STRIDE": 34340, "VERTEX_ATTRIB_ARRAY_TYPE": 34341, "VERTEX_SHADER": 35633, "VIEWPORT": 2978, "ZERO": 0};
const OPN = {"activeTexture": 0, "attachShader": 1, "bindBuffer": 2, "bindTexture": 3, "blendColor": 4, "blendEquation": 5, "blendEquationSeparate": 6, "blendFunc": 7, "blendFuncSeparate": 8, "clear": 9, "clearColor": 10, "clearDepth": 11, "clearStencil": 12, "colorMask": 13, "compileShader": 14, "cullFace": 15, "depthFunc": 16, "depthMask": 17, "depthRange": 18, "detachShader": 19, "disable": 20, "disableVertexAttribArray": 21, "drawArrays": 22, "enable": 23, "enableVertexAttribArray": 24, "finish": 25, "flush": 26, "framebufferRenderbuffer": 27, "framebufferTexture2D": 28, "frontFace": 29, "generateMipmap": 30, "hint": 31, "lineWidth": 32, "linkProgram": 33, "polygonOffset": 34, "renderbufferStorage": 35, "sampleCoverage": 36, "scissor": 37, "stencilFunc": 38, "stencilFuncSeparate": 39, "stencilMask": 40, "stencilMaskSeparate": 41, "stencilOp": 42, "stencilOpSeparate": 43, "texParameterf": 44, "texParameteri": 45, "uniform1f": 46, "uniform2f": 47, "uniform3f": 48, "uniform4f": 49, "uniform1i": 50, "uniform2i": 51, "uniform3i": 52, "uniform4i": 53, "useProgram": 54, "validateProgram": 55, "vertexAttrib1f": 56, "vertexAttrib2f": 57, "vertexAttrib3f": 58, "vertexAttrib4f": 59, "viewport": 60, "pixelStorei_gl": 61, "copyTexImage2D": 62, "copyTexSubImage2D": 63, "drawArraysInstanced": 64, "vertexAttribDivisor": 65, "bindVertexArray": 66, "create": 67, "createBuffer": 68, "createTexture": 69, "createProgram": 70, "createShader": 71, "createFramebuffer": 72, "createRenderbuffer": 73, "createVertexArray": 74, "deleteBuffer": 75, "deleteTexture": 76, "deleteProgram": 77, "deleteShader": 78, "deleteFramebuffer": 79, "deleteRenderbuffer": 80, "deleteVertexArray": 81, "bindFramebuffer": 82, "bindRenderbuffer": 83, "bufferData": 84, "bufferSubData": 85, "shaderSource": 86, "getShaderParameter": 87, "getProgramParameter": 88, "getShaderInfoLog": 89, "getProgramInfoLog": 90, "getShaderSource": 91, "getUniformLocation": 92, "getAttribLocation": 93, "bindAttribLocation": 94, "getActiveAttrib": 95, "getActiveUniform": 96, "uniformv": 97, "uniformMatrixv": 98, "vertexAttribPointer": 99, "drawElements": 100, "drawElementsInstanced": 101, "texImage2D": 102, "texSubImage2D": 103, "texImageSource": 104, "readPixels": 105, "getParameter": 106, "getError": 107, "isEnabled": 108, "checkFramebufferStatus": 109, "getBufferParameter": 110, "getTexParameter": 111, "getVertexAttrib": 112, "getRenderbufferParameter": 113, "getFramebufferAttachmentParameter": 114, "resize": 115, "compressedTexImage2D": 116, "vertexAttribv": 117, "getShaderPrecisionFormat": 118, "isObject": 119, "free": 120, "blitFramebuffer": 121, "renderbufferStorageMultisample": 122, "framebufferTextureLayer": 123, "texStorage2D": 124, "texStorage3D": 125, "copyTexSubImage3D": 126, "vertexAttribI4i": 127, "vertexAttribI4ui": 128, "uniform1ui": 129, "uniform2ui": 130, "uniform3ui": 131, "uniform4ui": 132, "bindBufferBase": 133, "bindBufferRange": 134, "uniformBlockBinding": 135, "bindSampler": 136, "samplerParameteri": 137, "samplerParameterf": 138, "beginQuery": 139, "endQuery": 140, "bindTransformFeedback": 141, "beginTransformFeedback": 142, "endTransformFeedback": 143, "pauseTransformFeedback": 144, "resumeTransformFeedback": 145, "copyBufferSubData": 146, "clearBufferfi": 147, "createSampler": 148, "deleteSampler": 149, "createQuery": 150, "deleteQuery": 151, "createTransformFeedback": 152, "deleteTransformFeedback": 153, "getUniformBlockIndex": 154, "getActiveUniformBlockParameter": 155, "getActiveUniformBlockName": 156, "getUniformIndices": 157, "getActiveUniforms": 158, "drawBuffers": 159, "clearBufferv": 160, "texImage3D": 161, "texSubImage3D": 162, "getBufferSubData": 163, "vertexAttribIPointer": 164, "drawRangeElements": 165, "getFragDataLocation": 166, "getIndexedParameter": 167, "getQueryParameter": 168, "getSamplerParameter": 169, "getInternalformatParameter": 170, "transformFeedbackVaryings": 171, "getTransformFeedbackVarying": 172, "uniformMatrixNMv": 173, "uniformuiv": 174, "vertexAttribIv": 175, "fenceSync": 176, "clientWaitSync": 177, "deleteSync": 178, "getSyncParameter": 179, "readBuffer": 180};
const SIMPLE = ["activeTexture", "attachShader", "bindBuffer", "bindTexture", "blendColor", "blendEquation", "blendEquationSeparate", "blendFunc", "blendFuncSeparate", "clear", "clearColor", "clearDepth", "clearStencil", "colorMask", "compileShader", "cullFace", "depthFunc", "depthMask", "depthRange", "detachShader", "disable", "disableVertexAttribArray", "drawArrays", "enable", "enableVertexAttribArray", "finish", "flush", "framebufferRenderbuffer", "framebufferTexture2D", "frontFace", "generateMipmap", "hint", "lineWidth", "linkProgram", "polygonOffset", "renderbufferStorage", "sampleCoverage", "scissor", "stencilFunc", "stencilFuncSeparate", "stencilMask", "stencilMaskSeparate", "stencilOp", "stencilOpSeparate", "texParameterf", "texParameteri", "uniform1f", "uniform2f", "uniform3f", "uniform4f", "uniform1i", "uniform2i", "uniform3i", "uniform4i", "useProgram", "validateProgram", "vertexAttrib1f", "vertexAttrib2f", "vertexAttrib3f", "vertexAttrib4f", "viewport", "pixelStorei_gl", "copyTexImage2D", "copyTexSubImage2D", "drawArraysInstanced", "vertexAttribDivisor", "bindVertexArray"];
const SIMPLE2 = ["blitFramebuffer", "renderbufferStorageMultisample", "framebufferTextureLayer", "texStorage2D", "texStorage3D", "copyTexSubImage3D", "vertexAttribI4i", "vertexAttribI4ui", "uniform1ui", "uniform2ui", "uniform3ui", "uniform4ui", "bindBufferBase", "bindBufferRange", "uniformBlockBinding", "bindSampler", "samplerParameteri", "samplerParameterf", "beginQuery", "endQuery", "bindTransformFeedback", "beginTransformFeedback", "endTransformFeedback", "pauseTransformFeedback", "resumeTransformFeedback", "copyBufferSubData", "clearBufferfi"];
const GLC2 = {"ACTIVE_ATTRIBUTES": 35721, "ACTIVE_TEXTURE": 34016, "ACTIVE_UNIFORMS": 35718, "ACTIVE_UNIFORM_BLOCKS": 35382, "ALIASED_LINE_WIDTH_RANGE": 33902, "ALIASED_POINT_SIZE_RANGE": 33901, "ALPHA": 6406, "ALPHA_BITS": 3413, "ALREADY_SIGNALED": 37146, "ALWAYS": 519, "ANY_SAMPLES_PASSED": 35887, "ANY_SAMPLES_PASSED_CONSERVATIVE": 36202, "ARRAY_BUFFER": 34962, "ARRAY_BUFFER_BINDING": 34964, "ATTACHED_SHADERS": 35717, "BACK": 1029, "BLEND": 3042, "BLEND_COLOR": 32773, "BLEND_DST_ALPHA": 32970, "BLEND_DST_RGB": 32968, "BLEND_EQUATION": 32777, "BLEND_EQUATION_ALPHA": 34877, "BLEND_EQUATION_RGB": 32777, "BLEND_SRC_ALPHA": 32971, "BLEND_SRC_RGB": 32969, "BLUE_BITS": 3412, "BOOL": 35670, "BOOL_VEC2": 35671, "BOOL_VEC3": 35672, "BOOL_VEC4": 35673, "BROWSER_DEFAULT_WEBGL": 37444, "BUFFER_SIZE": 34660, "BUFFER_USAGE": 34661, "BYTE": 5120, "CCW": 2305, "CLAMP_TO_EDGE": 33071, "COLOR": 6144, "COLOR_ATTACHMENT0": 36064, "COLOR_ATTACHMENT1": 36065, "COLOR_ATTACHMENT10": 36074, "COLOR_ATTACHMENT11": 36075, "COLOR_ATTACHMENT12": 36076, "COLOR_ATTACHMENT13": 36077, "COLOR_ATTACHMENT14": 36078, "COLOR_ATTACHMENT15": 36079, "COLOR_ATTACHMENT2": 36066, "COLOR_ATTACHMENT3": 36067, "COLOR_ATTACHMENT4": 36068, "COLOR_ATTACHMENT5": 36069, "COLOR_ATTACHMENT6": 36070, "COLOR_ATTACHMENT7": 36071, "COLOR_ATTACHMENT8": 36072, "COLOR_ATTACHMENT9": 36073, "COLOR_BUFFER_BIT": 16384, "COLOR_CLEAR_VALUE": 3106, "COLOR_WRITEMASK": 3107, "COMPARE_REF_TO_TEXTURE": 34894, "COMPILE_STATUS": 35713, "COMPRESSED_TEXTURE_FORMATS": 34467, "CONDITION_SATISFIED": 37148, "CONSTANT_ALPHA": 32771, "CONSTANT_COLOR": 32769, "CONTEXT_LOST_WEBGL": 37442, "COPY_READ_BUFFER": 36662, "COPY_READ_BUFFER_BINDING": 36662, "COPY_WRITE_BUFFER": 36663, "COPY_WRITE_BUFFER_BINDING": 36663, "CULL_FACE": 2884, "CULL_FACE_MODE": 2885, "CURRENT_PROGRAM": 35725, "CURRENT_QUERY": 34917, "CURRENT_VERTEX_ATTRIB": 34342, "CW": 2304, "DECR": 7683, "DECR_WRAP": 34056, "DELETE_STATUS": 35712, "DEPTH": 6145, "DEPTH24_STENCIL8": 35056, "DEPTH32F_STENCIL8": 36013, "DEPTH_ATTACHMENT": 36096, "DEPTH_BITS": 3414, "DEPTH_BUFFER_BIT": 256, "DEPTH_CLEAR_VALUE": 2931, "DEPTH_COMPONENT": 6402, "DEPTH_COMPONENT16": 33189, "DEPTH_COMPONENT24": 33190, "DEPTH_COMPONENT32F": 36012, "DEPTH_FUNC": 2932, "DEPTH_RANGE": 2928, "DEPTH_STENCIL": 34041, "DEPTH_STENCIL_ATTACHMENT": 33306, "DEPTH_TEST": 2929, "DEPTH_WRITEMASK": 2930, "DITHER": 3024, "DONT_CARE": 4352, "DRAW_BUFFER0": 34853, "DRAW_BUFFER1": 34854, "DRAW_BUFFER10": 34863, "DRAW_BUFFER11": 34864, "DRAW_BUFFER12": 34865, "DRAW_BUFFER13": 34866, "DRAW_BUFFER14": 34867, "DRAW_BUFFER15": 34868, "DRAW_BUFFER2": 34855, "DRAW_BUFFER3": 34856, "DRAW_BUFFER4": 34857, "DRAW_BUFFER5": 34858, "DRAW_BUFFER6": 34859, "DRAW_BUFFER7": 34860, "DRAW_BUFFER8": 34861, "DRAW_BUFFER9": 34862, "DRAW_FRAMEBUFFER": 36009, "DRAW_FRAMEBUFFER_BINDING": 36006, "DST_ALPHA": 772, "DST_COLOR": 774, "DYNAMIC_COPY": 35050, "DYNAMIC_DRAW": 35048, "DYNAMIC_READ": 35049, "ELEMENT_ARRAY_BUFFER": 34963, "ELEMENT_ARRAY_BUFFER_BINDING": 34965, "EQUAL": 514, "FASTEST": 4353, "FLOAT": 5126, "FLOAT_32_UNSIGNED_INT_24_8_REV": 36269, "FLOAT_MAT2": 35674, "FLOAT_MAT3": 35675, "FLOAT_MAT4": 35676, "FLOAT_VEC2": 35664, "FLOAT_VEC3": 35665, "FLOAT_VEC4": 35666, "FRAGMENT_SHADER": 35632, "FRAGMENT_SHADER_DERIVATIVE_HINT": 35723, "FRAMEBUFFER": 36160, "FRAMEBUFFER_ATTACHMENT_ALPHA_SIZE": 33301, "FRAMEBUFFER_ATTACHMENT_BLUE_SIZE": 33300, "FRAMEBUFFER_ATTACHMENT_COLOR_ENCODING": 33296, "FRAMEBUFFER_ATTACHMENT_COMPONENT_TYPE": 33297, "FRAMEBUFFER_ATTACHMENT_DEPTH_SIZE": 33302, "FRAMEBUFFER_ATTACHMENT_GREEN_SIZE": 33299, "FRAMEBUFFER_ATTACHMENT_OBJECT_NAME": 36049, "FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE": 36048, "FRAMEBUFFER_ATTACHMENT_RED_SIZE": 33298, "FRAMEBUFFER_ATTACHMENT_STENCIL_SIZE": 33303, "FRAMEBUFFER_ATTACHMENT_TEXTURE_CUBE_MAP_FACE": 36051, "FRAMEBUFFER_ATTACHMENT_TEXTURE_LAYER": 36052, "FRAMEBUFFER_ATTACHMENT_TEXTURE_LEVEL": 36050, "FRAMEBUFFER_BINDING": 36006, "FRAMEBUFFER_COMPLETE": 36053, "FRAMEBUFFER_DEFAULT": 33304, "FRAMEBUFFER_INCOMPLETE_ATTACHMENT": 36054, "FRAMEBUFFER_INCOMPLETE_DIMENSIONS": 36057, "FRAMEBUFFER_INCOMPLETE_MISSING_ATTACHMENT": 36055, "FRAMEBUFFER_INCOMPLETE_MULTISAMPLE": 36182, "FRAMEBUFFER_UNSUPPORTED": 36061, "FRONT": 1028, "FRONT_AND_BACK": 1032, "FRONT_FACE": 2886, "FUNC_ADD": 32774, "FUNC_REVERSE_SUBTRACT": 32779, "FUNC_SUBTRACT": 32778, "GENERATE_MIPMAP_HINT": 33170, "GEQUAL": 518, "GREATER": 516, "GREEN_BITS": 3411, "HALF_FLOAT": 5131, "HIGH_FLOAT": 36338, "HIGH_INT": 36341, "IMPLEMENTATION_COLOR_READ_FORMAT": 35739, "IMPLEMENTATION_COLOR_READ_TYPE": 35738, "INCR": 7682, "INCR_WRAP": 34055, "INT": 5124, "INTERLEAVED_ATTRIBS": 35980, "INT_2_10_10_10_REV": 36255, "INT_SAMPLER_2D": 36298, "INT_SAMPLER_2D_ARRAY": 36303, "INT_SAMPLER_3D": 36299, "INT_SAMPLER_CUBE": 36300, "INT_VEC2": 35667, "INT_VEC3": 35668, "INT_VEC4": 35669, "INVALID_ENUM": 1280, "INVALID_FRAMEBUFFER_OPERATION": 1286, "INVALID_INDEX": 4294967295, "INVALID_OPERATION": 1282, "INVALID_VALUE": 1281, "INVERT": 5386, "KEEP": 7680, "LEQUAL": 515, "LESS": 513, "LINEAR": 9729, "LINEAR_MIPMAP_LINEAR": 9987, "LINEAR_MIPMAP_NEAREST": 9985, "LINES": 1, "LINE_LOOP": 2, "LINE_STRIP": 3, "LINE_WIDTH": 2849, "LINK_STATUS": 35714, "LOW_FLOAT": 36336, "LOW_INT": 36339, "LUMINANCE": 6409, "LUMINANCE_ALPHA": 6410, "MAX": 32776, "MAX_3D_TEXTURE_SIZE": 32883, "MAX_ARRAY_TEXTURE_LAYERS": 35071, "MAX_CLIENT_WAIT_TIMEOUT_WEBGL": 37447, "MAX_COLOR_ATTACHMENTS": 36063, "MAX_COMBINED_FRAGMENT_UNIFORM_COMPONENTS": 35379, "MAX_COMBINED_TEXTURE_IMAGE_UNITS": 35661, "MAX_COMBINED_UNIFORM_BLOCKS": 35374, "MAX_COMBINED_VERTEX_UNIFORM_COMPONENTS": 35377, "MAX_CUBE_MAP_TEXTURE_SIZE": 34076, "MAX_DRAW_BUFFERS": 34852, "MAX_ELEMENTS_INDICES": 33001, "MAX_ELEMENTS_VERTICES": 33000, "MAX_ELEMENT_INDEX": 36203, "MAX_FRAGMENT_INPUT_COMPONENTS": 37157, "MAX_FRAGMENT_UNIFORM_BLOCKS": 35373, "MAX_FRAGMENT_UNIFORM_COMPONENTS": 35657, "MAX_FRAGMENT_UNIFORM_VECTORS": 36349, "MAX_PROGRAM_TEXEL_OFFSET": 35077, "MAX_RENDERBUFFER_SIZE": 34024, "MAX_SAMPLES": 36183, "MAX_SERVER_WAIT_TIMEOUT": 37137, "MAX_TEXTURE_IMAGE_UNITS": 34930, "MAX_TEXTURE_LOD_BIAS": 34045, "MAX_TEXTURE_SIZE": 3379, "MAX_TRANSFORM_FEEDBACK_INTERLEAVED_COMPONENTS": 35978, "MAX_TRANSFORM_FEEDBACK_SEPARATE_ATTRIBS": 35979, "MAX_TRANSFORM_FEEDBACK_SEPARATE_COMPONENTS": 35968, "MAX_UNIFORM_BLOCK_SIZE": 35376, "MAX_UNIFORM_BUFFER_BINDINGS": 35375, "MAX_VARYING_COMPONENTS": 35659, "MAX_VARYING_VECTORS": 36348, "MAX_VERTEX_ATTRIBS": 34921, "MAX_VERTEX_OUTPUT_COMPONENTS": 37154, "MAX_VERTEX_TEXTURE_IMAGE_UNITS": 35660, "MAX_VERTEX_UNIFORM_BLOCKS": 35371, "MAX_VERTEX_UNIFORM_COMPONENTS": 35658, "MAX_VERTEX_UNIFORM_VECTORS": 36347, "MAX_VIEWPORT_DIMS": 3386, "MEDIUM_FLOAT": 36337, "MEDIUM_INT": 36340, "MIN": 32775, "MIN_PROGRAM_TEXEL_OFFSET": 35076, "MIRRORED_REPEAT": 33648, "NEAREST": 9728, "NEAREST_MIPMAP_LINEAR": 9986, "NEAREST_MIPMAP_NEAREST": 9984, "NEVER": 512, "NICEST": 4354, "NONE": 0, "NOTEQUAL": 517, "NO_ERROR": 0, "OBJECT_TYPE": 37138, "ONE": 1, "ONE_MINUS_CONSTANT_ALPHA": 32772, "ONE_MINUS_CONSTANT_COLOR": 32770, "ONE_MINUS_DST_ALPHA": 773, "ONE_MINUS_DST_COLOR": 775, "ONE_MINUS_SRC_ALPHA": 771, "ONE_MINUS_SRC_COLOR": 769, "OUT_OF_MEMORY": 1285, "PACK_ALIGNMENT": 3333, "PACK_ROW_LENGTH": 3330, "PACK_SKIP_PIXELS": 3332, "PACK_SKIP_ROWS": 3331, "PIXEL_PACK_BUFFER": 35051, "PIXEL_PACK_BUFFER_BINDING": 35053, "PIXEL_UNPACK_BUFFER": 35052, "PIXEL_UNPACK_BUFFER_BINDING": 35055, "POINTS": 0, "POLYGON_OFFSET_FACTOR": 32824, "POLYGON_OFFSET_FILL": 32823, "POLYGON_OFFSET_UNITS": 10752, "QUERY_RESULT": 34918, "QUERY_RESULT_AVAILABLE": 34919, "R11F_G11F_B10F": 35898, "R16F": 33325, "R16I": 33331, "R16UI": 33332, "R32F": 33326, "R32I": 33333, "R32UI": 33334, "R8": 33321, "R8I": 33329, "R8UI": 33330, "R8_SNORM": 36756, "RASTERIZER_DISCARD": 35977, "READ_BUFFER": 3074, "READ_FRAMEBUFFER": 36008, "READ_FRAMEBUFFER_BINDING": 36010, "RED": 6403, "RED_BITS": 3410, "RED_INTEGER": 36244, "RENDERBUFFER": 36161, "RENDERBUFFER_ALPHA_SIZE": 36179, "RENDERBUFFER_BINDING": 36007, "RENDERBUFFER_BLUE_SIZE": 36178, "RENDERBUFFER_DEPTH_SIZE": 36180, "RENDERBUFFER_GREEN_SIZE": 36177, "RENDERBUFFER_HEIGHT": 36163, "RENDERBUFFER_INTERNAL_FORMAT": 36164, "RENDERBUFFER_RED_SIZE": 36176, "RENDERBUFFER_SAMPLES": 36011, "RENDERBUFFER_STENCIL_SIZE": 36181, "RENDERBUFFER_WIDTH": 36162, "RENDERER": 7937, "REPEAT": 10497, "REPLACE": 7681, "RG": 33319, "RG16F": 33327, "RG16I": 33337, "RG16UI": 33338, "RG32F": 33328, "RG32I": 33339, "RG32UI": 33340, "RG8": 33323, "RG8I": 33335, "RG8UI": 33336, "RG8_SNORM": 36757, "RGB": 6407, "RGB10_A2": 32857, "RGB10_A2UI": 36975, "RGB16F": 34843, "RGB16I": 36233, "RGB16UI": 36215, "RGB32F": 34837, "RGB32I": 36227, "RGB32UI": 36209, "RGB565": 36194, "RGB5_A1": 32855, "RGB8": 32849, "RGB8I": 36239, "RGB8UI": 36221, "RGB8_SNORM": 36758, "RGB9_E5": 35901, "RGBA": 6408, "RGBA16F": 34842, "RGBA16I": 36232, "RGBA16UI": 36214, "RGBA32F": 34836, "RGBA32I": 36226, "RGBA32UI": 36208, "RGBA4": 32854, "RGBA8": 32856, "RGBA8I": 36238, "RGBA8UI": 36220, "RGBA8_SNORM": 36759, "RGBA_INTEGER": 36249, "RGB_INTEGER": 36248, "RG_INTEGER": 33320, "SAMPLER_2D": 35678, "SAMPLER_2D_ARRAY": 36289, "SAMPLER_2D_ARRAY_SHADOW": 36292, "SAMPLER_2D_SHADOW": 35682, "SAMPLER_3D": 35679, "SAMPLER_BINDING": 35097, "SAMPLER_CUBE": 35680, "SAMPLER_CUBE_SHADOW": 36293, "SAMPLES": 32937, "SAMPLE_ALPHA_TO_COVERAGE": 32926, "SAMPLE_BUFFERS": 32936, "SAMPLE_COVERAGE": 32928, "SAMPLE_COVERAGE_INVERT": 32939, "SAMPLE_COVERAGE_VALUE": 32938, "SCISSOR_BOX": 3088, "SCISSOR_TEST": 3089, "SEPARATE_ATTRIBS": 35981, "SHADER_TYPE": 35663, "SHADING_LANGUAGE_VERSION": 35724, "SHORT": 5122, "SIGNALED": 37145, "SIGNED_NORMALIZED": 36764, "SRC_ALPHA": 770, "SRC_ALPHA_SATURATE": 776, "SRC_COLOR": 768, "SRGB": 35904, "SRGB8": 35905, "SRGB8_ALPHA8": 35907, "STATIC_COPY": 35046, "STATIC_DRAW": 35044, "STATIC_READ": 35045, "STENCIL": 6146, "STENCIL_ATTACHMENT": 36128, "STENCIL_BACK_FAIL": 34817, "STENCIL_BACK_FUNC": 34816, "STENCIL_BACK_PASS_DEPTH_FAIL": 34818, "STENCIL_BACK_PASS_DEPTH_PASS": 34819, "STENCIL_BACK_REF": 36003, "STENCIL_BACK_VALUE_MASK": 36004, "STENCIL_BACK_WRITEMASK": 36005, "STENCIL_BITS": 3415, "STENCIL_BUFFER_BIT": 1024, "STENCIL_CLEAR_VALUE": 2961, "STENCIL_FAIL": 2964, "STENCIL_FUNC": 2962, "STENCIL_INDEX8": 36168, "STENCIL_PASS_DEPTH_FAIL": 2965, "STENCIL_PASS_DEPTH_PASS": 2966, "STENCIL_REF": 2967, "STENCIL_TEST": 2960, "STENCIL_VALUE_MASK": 2963, "STENCIL_WRITEMASK": 2968, "STREAM_COPY": 35042, "STREAM_DRAW": 35040, "STREAM_READ": 35041, "SUBPIXEL_BITS": 3408, "SYNC_CONDITION": 37139, "SYNC_FENCE": 37142, "SYNC_FLAGS": 37141, "SYNC_FLUSH_COMMANDS_BIT": 1, "SYNC_GPU_COMMANDS_COMPLETE": 37143, "SYNC_STATUS": 37140, "TEXTURE": 5890, "TEXTURE0": 33984, "TEXTURE1": 33985, "TEXTURE10": 33994, "TEXTURE11": 33995, "TEXTURE12": 33996, "TEXTURE13": 33997, "TEXTURE14": 33998, "TEXTURE15": 33999, "TEXTURE16": 34000, "TEXTURE17": 34001, "TEXTURE18": 34002, "TEXTURE19": 34003, "TEXTURE2": 33986, "TEXTURE20": 34004, "TEXTURE21": 34005, "TEXTURE22": 34006, "TEXTURE23": 34007, "TEXTURE24": 34008, "TEXTURE25": 34009, "TEXTURE26": 34010, "TEXTURE27": 34011, "TEXTURE28": 34012, "TEXTURE29": 34013, "TEXTURE3": 33987, "TEXTURE30": 34014, "TEXTURE31": 34015, "TEXTURE4": 33988, "TEXTURE5": 33989, "TEXTURE6": 33990, "TEXTURE7": 33991, "TEXTURE8": 33992, "TEXTURE9": 33993, "TEXTURE_2D": 3553, "TEXTURE_2D_ARRAY": 35866, "TEXTURE_3D": 32879, "TEXTURE_BASE_LEVEL": 33084, "TEXTURE_BINDING_2D": 32873, "TEXTURE_BINDING_2D_ARRAY": 35869, "TEXTURE_BINDING_3D": 32874, "TEXTURE_BINDING_CUBE_MAP": 34068, "TEXTURE_COMPARE_FUNC": 34893, "TEXTURE_COMPARE_MODE": 34892, "TEXTURE_CUBE_MAP": 34067, "TEXTURE_CUBE_MAP_NEGATIVE_X": 34070, "TEXTURE_CUBE_MAP_NEGATIVE_Y": 34072, "TEXTURE_CUBE_MAP_NEGATIVE_Z": 34074, "TEXTURE_CUBE_MAP_POSITIVE_X": 34069, "TEXTURE_CUBE_MAP_POSITIVE_Y": 34071, "TEXTURE_CUBE_MAP_POSITIVE_Z": 34073, "TEXTURE_IMMUTABLE_FORMAT": 37167, "TEXTURE_IMMUTABLE_LEVELS": 33503, "TEXTURE_MAG_FILTER": 10240, "TEXTURE_MAX_LEVEL": 33085, "TEXTURE_MAX_LOD": 33083, "TEXTURE_MIN_FILTER": 10241, "TEXTURE_MIN_LOD": 33082, "TEXTURE_WRAP_R": 32882, "TEXTURE_WRAP_S": 10242, "TEXTURE_WRAP_T": 10243, "TIMEOUT_EXPIRED": 37147, "TRANSFORM_FEEDBACK": 36386, "TRANSFORM_FEEDBACK_ACTIVE": 36388, "TRANSFORM_FEEDBACK_BINDING": 36389, "TRANSFORM_FEEDBACK_BUFFER": 35982, "TRANSFORM_FEEDBACK_BUFFER_BINDING": 35983, "TRANSFORM_FEEDBACK_BUFFER_MODE": 35967, "TRANSFORM_FEEDBACK_BUFFER_SIZE": 35973, "TRANSFORM_FEEDBACK_BUFFER_START": 35972, "TRANSFORM_FEEDBACK_PAUSED": 36387, "TRANSFORM_FEEDBACK_PRIMITIVES_WRITTEN": 35976, "TRANSFORM_FEEDBACK_VARYINGS": 35971, "TRIANGLES": 4, "TRIANGLE_FAN": 6, "TRIANGLE_STRIP": 5, "UNIFORM_ARRAY_STRIDE": 35388, "UNIFORM_BLOCK_ACTIVE_UNIFORMS": 35394, "UNIFORM_BLOCK_ACTIVE_UNIFORM_INDICES": 35395, "UNIFORM_BLOCK_BINDING": 35391, "UNIFORM_BLOCK_DATA_SIZE": 35392, "UNIFORM_BLOCK_INDEX": 35386, "UNIFORM_BLOCK_REFERENCED_BY_FRAGMENT_SHADER": 35398, "UNIFORM_BLOCK_REFERENCED_BY_VERTEX_SHADER": 35396, "UNIFORM_BUFFER": 35345, "UNIFORM_BUFFER_BINDING": 35368, "UNIFORM_BUFFER_OFFSET_ALIGNMENT": 35380, "UNIFORM_BUFFER_SIZE": 35370, "UNIFORM_BUFFER_START": 35369, "UNIFORM_IS_ROW_MAJOR": 35390, "UNIFORM_MATRIX_STRIDE": 35389, "UNIFORM_OFFSET": 35387, "UNIFORM_SIZE": 35384, "UNIFORM_TYPE": 35383, "UNPACK_ALIGNMENT": 3317, "UNPACK_COLORSPACE_CONVERSION_WEBGL": 37443, "UNPACK_FLIP_Y_WEBGL": 37440, "UNPACK_IMAGE_HEIGHT": 32878, "UNPACK_PREMULTIPLY_ALPHA_WEBGL": 37441, "UNPACK_ROW_LENGTH": 3314, "UNPACK_SKIP_IMAGES": 32877, "UNPACK_SKIP_PIXELS": 3316, "UNPACK_SKIP_ROWS": 3315, "UNSIGNALED": 37144, "UNSIGNED_BYTE": 5121, "UNSIGNED_INT": 5125, "UNSIGNED_INT_10F_11F_11F_REV": 35899, "UNSIGNED_INT_24_8": 34042, "UNSIGNED_INT_2_10_10_10_REV": 33640, "UNSIGNED_INT_5_9_9_9_REV": 35902, "UNSIGNED_INT_SAMPLER_2D": 36306, "UNSIGNED_INT_SAMPLER_2D_ARRAY": 36311, "UNSIGNED_INT_SAMPLER_3D": 36307, "UNSIGNED_INT_SAMPLER_CUBE": 36308, "UNSIGNED_INT_VEC2": 36294, "UNSIGNED_INT_VEC3": 36295, "UNSIGNED_INT_VEC4": 36296, "UNSIGNED_NORMALIZED": 35863, "UNSIGNED_SHORT": 5123, "UNSIGNED_SHORT_4_4_4_4": 32819, "UNSIGNED_SHORT_5_5_5_1": 32820, "UNSIGNED_SHORT_5_6_5": 33635, "VALIDATE_STATUS": 35715, "VENDOR": 7936, "VERSION": 7938, "VERTEX_ARRAY_BINDING": 34229, "VERTEX_ATTRIB_ARRAY_BUFFER_BINDING": 34975, "VERTEX_ATTRIB_ARRAY_DIVISOR": 35070, "VERTEX_ATTRIB_ARRAY_ENABLED": 34338, "VERTEX_ATTRIB_ARRAY_INTEGER": 35069, "VERTEX_ATTRIB_ARRAY_NORMALIZED": 34922, "VERTEX_ATTRIB_ARRAY_POINTER": 34373, "VERTEX_ATTRIB_ARRAY_SIZE": 34339, "VERTEX_ATTRIB_ARRAY_STRIDE": 34340, "VERTEX_ATTRIB_ARRAY_TYPE": 34341, "VERTEX_SHADER": 35633, "VIEWPORT": 2978, "WAIT_FAILED": 37149, "ZERO": 0};
  const G = globalThis;
  class WebGLObject { constructor(id, kind) { this._id = id; this._k = kind; } }
  class WebGLBuffer extends WebGLObject {} class WebGLTexture extends WebGLObject {} class WebGLProgram extends WebGLObject {}
  class WebGLShader extends WebGLObject {} class WebGLFramebuffer extends WebGLObject {} class WebGLRenderbuffer extends WebGLObject {}
  class WebGLVertexArrayObject extends WebGLObject {}
  class WebGLUniformLocation { constructor(loc, prog) { this._loc = loc; this._p = prog; } }
  class WebGLActiveInfo { constructor(o) { this.name = o.name; this.size = o.size; this.type = o.type; } }
  class WebGLShaderPrecisionFormat { constructor(o) { this.rangeMin = o.rangeMin; this.rangeMax = o.rangeMax; this.precision = o.precision; } }
  const id = (o) => (o && o._id !== undefined ? o._id : 0);
  const val = (a) => (a && a._id !== undefined ? a._id : a && a._loc !== undefined ? a._loc : a === true ? 1 : a === false ? 0 : a == null ? 0 : a);
  // getParameter: which kind of value an enum gives (the rest are integers; the bindings are kept here)
  const P_STR = [0x1F00, 0x1F01, 0x1F02, 0x8B8C];
  const P_I4 = [0x0BA2, 0x0C10], P_I2 = [0x0D3A], P_F2 = [0x846E, 0x846D, 0x0B70], P_F4 = [0x0C22, 0x8005], P_B4 = [0x0C23];
  const P_B = [0x0B72, 0x0BE2, 0x0B44, 0x0B71, 0x0BD0, 0x8037, 0x80AB, 0x0C11, 0x0B90, 0x80A0, 0x809E];
  const P_F = [0x0B73, 0x0B21, 0x8038, 0x2A00, 0x80AA];
  // the shared implementation: WebGLRenderingContext and WebGL2RenderingContext are siblings (as in browsers, where
  // neither is an instance of the other - three.js tells WebGL 1 from 2 that way)
  class WebGLContextBase {
    constructor(canvas, attrs) {
      this.canvas = canvas; this._attrs = Object.assign({ alpha: true, depth: true, stencil: false, antialias: false, premultipliedAlpha: true, preserveDrawingBuffer: false, powerPreference: 'default', failIfMajorPerformanceCaveat: false }, attrs || {});
      this._cid = G.__ppCanvasNewId();
      this._w = +canvas.getAttribute('width') || 300; this._h = +canvas.getAttribute('height') || 150;
      this._c = G.__N.gl(0, OPN.create, this._w, this._h, this._cid);
      this._bind = {}; this._flip = false; this._premul = false; this._lost = false;
      if (this._c) { canvas.__ppinternal = true; canvas.setAttribute('data-ppcanvas', String(this._cid)); canvas.__ppinternal = false; }
    }
    get drawingBufferWidth() { return this._w; } get drawingBufferHeight() { return this._h; }
    _gl(op, ...a) { return G.__N.gl(this._c, op, ...a); }
    _dirty() { if (G.__ppMarkDirty) G.__ppMarkDirty(); }
    _resize() { const w = +this.canvas.getAttribute('width') || 300, h = +this.canvas.getAttribute('height') || 150; if (w !== this._w || h !== this._h) { this._w = w; this._h = h; this._gl(OPN.resize, w, h); this._dirty(); } }
    getContextAttributes() { return Object.assign({}, this._attrs); }
    isContextLost() { return false; }
    getSupportedExtensions() { return ['OES_vertex_array_object', 'ANGLE_instanced_arrays', 'OES_element_index_uint', 'OES_standard_derivatives', 'OES_texture_float', 'EXT_blend_minmax', 'WEBGL_lose_context']; }
    getExtension(n) {
      const s = this;
      switch (n) {
        case 'OES_vertex_array_object': return { VERTEX_ARRAY_BINDING_OES: 0x85B5, createVertexArrayOES: () => new WebGLVertexArrayObject(s._gl(OPN.createVertexArray), 'vao'),
          deleteVertexArrayOES: (v) => s._gl(OPN.deleteVertexArray, id(v)), isVertexArrayOES: (v) => !!v, bindVertexArrayOES: (v) => s._gl(OPN.bindVertexArray, id(v)) };
        case 'ANGLE_instanced_arrays': return { VERTEX_ATTRIB_ARRAY_DIVISOR_ANGLE: 0x88FE, drawArraysInstancedANGLE: (m, f, c, n) => { s._gl(OPN.drawArraysInstanced, m, f, c, n); s._dirty(); },
          drawElementsInstancedANGLE: (m, c, t, o, n) => { s._gl(OPN.drawElementsInstanced, m, c, t, o, n); s._dirty(); }, vertexAttribDivisorANGLE: (i, d) => s._gl(OPN.vertexAttribDivisor, i, d) };
        case 'OES_element_index_uint': case 'OES_texture_float': case 'EXT_blend_minmax': return n === 'EXT_blend_minmax' ? { MIN_EXT: 0x8007, MAX_EXT: 0x8008 } : {};
        case 'OES_standard_derivatives': return { FRAGMENT_SHADER_DERIVATIVE_HINT_OES: 0x8B8B };
        case 'WEBGL_lose_context': return { loseContext() {}, restoreContext() {} };
        default: return null;
      }
    }
    // objects
    createBuffer() { return new WebGLBuffer(this._gl(OPN.createBuffer), 'buffer'); }
    createTexture() { return new WebGLTexture(this._gl(OPN.createTexture), 'texture'); }
    createProgram() { return new WebGLProgram(this._gl(OPN.createProgram), 'program'); }
    createShader(t) { return new WebGLShader(this._gl(OPN.createShader, t), 'shader'); }
    createFramebuffer() { return new WebGLFramebuffer(this._gl(OPN.createFramebuffer), 'fb'); }
    createRenderbuffer() { return new WebGLRenderbuffer(this._gl(OPN.createRenderbuffer), 'rb'); }
    deleteBuffer(o) { if (o) this._gl(OPN.deleteBuffer, id(o)); } deleteTexture(o) { if (o) this._gl(OPN.deleteTexture, id(o)); }
    deleteProgram(o) { if (o) this._gl(OPN.deleteProgram, id(o)); } deleteShader(o) { if (o) this._gl(OPN.deleteShader, id(o)); }
    deleteFramebuffer(o) { if (o) this._gl(OPN.deleteFramebuffer, id(o)); } deleteRenderbuffer(o) { if (o) this._gl(OPN.deleteRenderbuffer, id(o)); }
    isBuffer(o) { return !!o && this._gl(OPN.isObject, 0, id(o)); } isTexture(o) { return !!o && this._gl(OPN.isObject, 1, id(o)); } isProgram(o) { return !!o && this._gl(OPN.isObject, 2, id(o)); }
    isShader(o) { return !!o && this._gl(OPN.isObject, 3, id(o)); } isFramebuffer(o) { return !!o && this._gl(OPN.isObject, 4, id(o)); } isRenderbuffer(o) { return !!o && this._gl(OPN.isObject, 5, id(o)); }
    // bindings (kept for getParameter)
    bindBuffer(t, b) { this._bind[t] = b || null; this._gl(OPN.bindBuffer, t, id(b)); }
    bindTexture(t, x) { this._bind[t === 0x0DE1 ? 0x8069 : 0x8514] = x || null; this._gl(OPN.bindTexture, t, id(x)); }
    bindFramebuffer(t, f) { this._bind[0x8CA6] = f || null; this._gl(OPN.bindFramebuffer, t, id(f)); }
    bindRenderbuffer(t, r) { this._bind[0x8CA7] = r || null; this._gl(OPN.bindRenderbuffer, t, id(r)); }
    useProgram(p) { this._bind[0x8B8D] = p || null; this._gl(OPN.useProgram, id(p)); }
    // data
    bufferData(t, d, u) { if (typeof d === 'number') this._gl(OPN.bufferData, t, null, d, u); else this._gl(OPN.bufferData, t, d, 0, u); }
    bufferSubData(t, off, d) { this._gl(OPN.bufferSubData, t, off, d); }
    shaderSource(s, src) { this._gl(OPN.shaderSource, id(s), String(src)); s._src = String(src); }
    getShaderSource(s) { return s && s._src !== undefined ? s._src : null; }
    getShaderParameter(s, p) { return this._gl(OPN.getShaderParameter, id(s), p); }
    getProgramParameter(p, n) { return this._gl(OPN.getProgramParameter, id(p), n); }
    getShaderInfoLog(s) { return this._gl(OPN.getShaderInfoLog, id(s)); }
    getProgramInfoLog(p) { return this._gl(OPN.getProgramInfoLog, id(p)); }
    getAttachedShaders() { return []; }
    getUniformLocation(p, n) { const l = this._gl(OPN.getUniformLocation, id(p), String(n)); return l === null || l === undefined ? null : new WebGLUniformLocation(l, p); }
    getAttribLocation(p, n) { return this._gl(OPN.getAttribLocation, id(p), String(n)); }
    bindAttribLocation(p, i, n) { this._gl(OPN.bindAttribLocation, id(p), i, String(n)); }
    getActiveAttrib(p, i) { const o = this._gl(OPN.getActiveAttrib, id(p), i); return o ? new WebGLActiveInfo(o) : null; }
    getActiveUniform(p, i) { const o = this._gl(OPN.getActiveUniform, id(p), i); return o ? new WebGLActiveInfo(o) : null; }
    getUniform() { return null; }
    getShaderPrecisionFormat() { return new WebGLShaderPrecisionFormat(this._gl(OPN.getShaderPrecisionFormat)); }
    vertexAttribPointer(i, s, t, n, st, off) { this._gl(OPN.vertexAttribPointer, i, s, t, n ? 1 : 0, st, off); }
    drawArrays(m, f, c) { this._gl(OPN.drawArrays, m, f, c); this._dirty(); }
    drawElements(m, c, t, o) { this._gl(OPN.drawElements, m, c, t, o); this._dirty(); }
    clear(b) { this._gl(OPN.clear, b); this._dirty(); }
    pixelStorei(p, v) { if (p === 0x9240) this._flip = !!v; if (p === 0x9241) this._premul = !!v; this._gl(OPN.pixelStorei_gl, p, v === true ? 1 : v === false ? 0 : v); }
    // pictures: (t, l, ifmt, w, h, border, fmt, type, pixels) or (t, l, ifmt, fmt, type, source)
    texImage2D(t, l, ifmt, a, b, c, d, e, f) {
      if (arguments.length >= 9 || (arguments.length >= 8 && typeof a === 'number' && typeof b === 'number' && typeof d === 'number')) { this._gl(OPN.texImage2D, t, l, ifmt, a, b, c, d, e, f == null ? null : f); return; }
      this._texSource(t, l, c, false, 0, 0);
    }
    texSubImage2D(t, l, x, y, a, b, c, d, e) {
      if (arguments.length >= 9) { this._gl(OPN.texSubImage2D, t, l, x, y, a, b, c, d, e); return; }
      this._texSource(t, l, c, true, x, y);
    }
    _texSource(t, l, src, sub, x, y, ifmt) {
      if (!src) return;
      let rgba = null, w = 0, h = 0;
      if (src.__ppimg) { rgba = src.__ppimg.data; w = src.__ppimg.w; h = src.__ppimg.h; }   // an <img> a script loaded
      else if (src.data && src.width && src.height && !src.getContext) { rgba = src.data.buffer || src.data; w = src.width; h = src.height; }   // ImageData
      else if (src.getContext && src.__pp2d) { const im = src.__pp2d.getImageData(0, 0, src.width, src.height); rgba = im.data.buffer; w = im.width; h = im.height; }   // a 2D canvas
      else if (src.tagName === 'IMG') { this._gl(OPN.texImageSource, t, l, src.src || '', sub ? 1 : 0, x, y, null, 0, 0, ifmt || 0); return; }   // a page picture the layout loaded
      if (rgba) this._gl(OPN.texImageSource, t, l, '', sub ? 1 : 0, x, y, rgba, w, h, ifmt || 0);
    }
    compressedTexImage2D() {} compressedTexSubImage2D() {}
    readPixels(x, y, w, h, f, t, d) { this._gl(OPN.readPixels, x, y, w, h, f, t, d); }
    // uniforms with arrays
    uniform1fv(l, v) { if (l) this._gl(OPN.uniformv, 0, 1, l._loc, new Float32Array(v)); } uniform2fv(l, v) { if (l) this._gl(OPN.uniformv, 0, 2, l._loc, new Float32Array(v)); }
    uniform3fv(l, v) { if (l) this._gl(OPN.uniformv, 0, 3, l._loc, new Float32Array(v)); } uniform4fv(l, v) { if (l) this._gl(OPN.uniformv, 0, 4, l._loc, new Float32Array(v)); }
    uniform1iv(l, v) { if (l) this._gl(OPN.uniformv, 1, 1, l._loc, new Int32Array(v)); } uniform2iv(l, v) { if (l) this._gl(OPN.uniformv, 1, 2, l._loc, new Int32Array(v)); }
    uniform3iv(l, v) { if (l) this._gl(OPN.uniformv, 1, 3, l._loc, new Int32Array(v)); } uniform4iv(l, v) { if (l) this._gl(OPN.uniformv, 1, 4, l._loc, new Int32Array(v)); }
    uniformMatrix2fv(l, t, v) { if (l) this._gl(OPN.uniformMatrixv, 2, l._loc, t ? 1 : 0, new Float32Array(v)); }
    uniformMatrix3fv(l, t, v) { if (l) this._gl(OPN.uniformMatrixv, 3, l._loc, t ? 1 : 0, new Float32Array(v)); }
    uniformMatrix4fv(l, t, v) { if (l) this._gl(OPN.uniformMatrixv, 4, l._loc, t ? 1 : 0, new Float32Array(v)); }
    vertexAttrib1fv(i, v) { this._gl(OPN.vertexAttribv, i, 1, new Float32Array(v)); } vertexAttrib2fv(i, v) { this._gl(OPN.vertexAttribv, i, 2, new Float32Array(v)); }
    vertexAttrib3fv(i, v) { this._gl(OPN.vertexAttribv, i, 3, new Float32Array(v)); } vertexAttrib4fv(i, v) { this._gl(OPN.vertexAttribv, i, 4, new Float32Array(v)); }
    // queries
    getError() { return this._gl(OPN.getError) || 0; }
    isEnabled(c) { return !!this._gl(OPN.isEnabled, c); }
    checkFramebufferStatus(t) { return this._gl(OPN.checkFramebufferStatus, t); }
    getBufferParameter(t, p) { return this._gl(OPN.getBufferParameter, t, p); }
    getTexParameter(t, p) { return this._gl(OPN.getTexParameter, t, p); }
    getRenderbufferParameter(t, p) { return this._gl(OPN.getRenderbufferParameter, t, p); }
    getFramebufferAttachmentParameter(t, a, p) { return this._gl(OPN.getFramebufferAttachmentParameter, t, a, p); }
    getVertexAttrib(i, p) { return this._gl(OPN.getVertexAttrib, i, p); }
    getVertexAttribOffset() { return 0; }
    getParameter(p) {
      if (p === 0x1F02) return 'WebGL 1.0 (PS Play ppweb)'; if (p === 0x8B8C) return 'WebGL GLSL ES 1.0 (PS Play ppweb)';
      if (p === 0x1F00) return 'PS Play'; if (p === 0x1F01) return 'ppweb WebGL (Mesa)';
      if (p === 0x9240) return this._flip; if (p === 0x9241) return this._premul; if (p === 0x9243) return 0x9244;
      if (p === 0x8894 || p === 0x8895 || p === 0x8B8D || p === 0x8CA6 || p === 0x8CA7 || p === 0x8069 || p === 0x8514) return this._bind[p] || null;
      if (P_STR.indexOf(p) >= 0) return this._gl(OPN.getParameter, p, 6, 0);
      if (P_I4.indexOf(p) >= 0) return new Int32Array(this._gl(OPN.getParameter, p, 1, 4)); if (P_I2.indexOf(p) >= 0) return new Int32Array(this._gl(OPN.getParameter, p, 1, 2));
      if (P_F2.indexOf(p) >= 0) return new Float32Array(this._gl(OPN.getParameter, p, 3, 2)); if (P_F4.indexOf(p) >= 0) return new Float32Array(this._gl(OPN.getParameter, p, 3, 4));
      if (P_B4.indexOf(p) >= 0) return this._gl(OPN.getParameter, p, 5, 4); if (P_B.indexOf(p) >= 0) return this._gl(OPN.getParameter, p, 4, 0);
      if (P_F.indexOf(p) >= 0) return this._gl(OPN.getParameter, p, 2, 0);
      return this._gl(OPN.getParameter, p, 0, 0);
    }
  }
  // the simple ones: the arguments as numbers (objects -> their ids, booleans -> 0 / 1)
  for (const n of SIMPLE) {
    if (WebGLContextBase.prototype[n]) continue;
    const op = OPN[n];
    WebGLContextBase.prototype[n] = function (...a) { return G.__N.gl(this._c, op, ...a.map(val)); };
  }
  class WebGLRenderingContext extends WebGLContextBase {}
  for (const k of Object.keys(GLC)) { WebGLContextBase.prototype[k] = GLC[k]; WebGLRenderingContext[k] = GLC[k]; }
  for (const k of Object.keys(GLC2)) if (WebGLContextBase.prototype[k] === undefined && GLC[k] === undefined && /^(RGBA8)$/.test(k)) { WebGLContextBase.prototype[k] = GLC2[k]; WebGLRenderingContext[k] = GLC2[k]; }
  G.WebGLRenderingContext = WebGLRenderingContext; G.WebGLBuffer = WebGLBuffer; G.WebGLTexture = WebGLTexture; G.WebGLProgram = WebGLProgram;
  G.WebGLShader = WebGLShader; G.WebGLFramebuffer = WebGLFramebuffer; G.WebGLRenderbuffer = WebGLRenderbuffer; G.WebGLUniformLocation = WebGLUniformLocation;
  G.WebGLActiveInfo = WebGLActiveInfo; G.WebGLShaderPrecisionFormat = WebGLShaderPrecisionFormat;
  G.__ppMakeWebGL = (canvas, attrs) => { const g = new WebGLRenderingContext(canvas, attrs); return g._c ? g : null; };
  // ---------------------------------------------------------------- WebGL 2 (b52)
  class WebGLSampler extends WebGLObject {} class WebGLQuery extends WebGLObject {} class WebGLTransformFeedback extends WebGLObject {}
  class WebGLSync { constructor(id) { this._sid = id; } }
  const isView = (d) => ArrayBuffer.isView(d) || d instanceof ArrayBuffer;
  const isSource = (d) => d && typeof d === 'object' && !isView(d);
  // a view of (data, srcOffset in elements, length in elements)
  const sub = (d, off, len) => {
    if (off === undefined && len === undefined) return d;
    off = off || 0;
    if (d instanceof ArrayBuffer) d = new Uint8Array(d);
    if (d instanceof DataView) d = new Uint8Array(d.buffer, d.byteOffset, d.byteLength);
    return len ? d.subarray(off, off + len) : d.subarray(off);
  };
  class WebGL2RenderingContext extends WebGLContextBase {
    getSupportedExtensions() { return ['EXT_color_buffer_float', 'EXT_color_buffer_half_float', 'EXT_float_blend', 'OES_texture_float_linear', 'EXT_texture_filter_anisotropic', 'WEBGL_lose_context']; }
    getExtension(n) {
      switch (n) {
        case 'EXT_color_buffer_float': case 'EXT_color_buffer_half_float': case 'EXT_float_blend': case 'OES_texture_float_linear': return {};
        case 'EXT_texture_filter_anisotropic': return { TEXTURE_MAX_ANISOTROPY_EXT: 0x84FE, MAX_TEXTURE_MAX_ANISOTROPY_EXT: 0x84FF };
        case 'WEBGL_lose_context': return { loseContext() {}, restoreContext() {} };
        default: return null;
      }
    }
    getParameter(p) {
      if (p === 0x1F02) return 'WebGL 2.0 (PS Play ppweb)'; if (p === 0x8B8C) return 'WebGL GLSL ES 3.00 (PS Play ppweb)';
      if (p === 0x85B5 || p === 0x8A28 || p === 0x8CAA || p === 0x8C1D || p === 0x806A || p === 0x8919 || p === 0x8F36 || p === 0x8F37 || p === 0x8E25 || p === 0x88ED || p === 0x88EF) return this._bind[p] || null;
      if (p === 0x84FF) return this._gl(OPN.getParameter, p, 2, 0);
      return super.getParameter(p);
    }
    // objects
    createVertexArray() { return new WebGLVertexArrayObject(this._gl(OPN.createVertexArray), 'vao'); }
    deleteVertexArray(o) { if (o) this._gl(OPN.deleteVertexArray, id(o)); }
    isVertexArray(o) { return !!o && o instanceof WebGLVertexArrayObject; }
    bindVertexArray(o) { this._bind[0x85B5] = o || null; this._gl(OPN.bindVertexArray, id(o)); }
    createSampler() { return new WebGLSampler(this._gl(OPN.createSampler), 'sampler'); } deleteSampler(o) { if (o) this._gl(OPN.deleteSampler, id(o)); }
    isSampler(o) { return !!o && o instanceof WebGLSampler; }
    bindSampler(u, s2) { this._gl(OPN.bindSampler, u, id(s2)); }
    createQuery() { return new WebGLQuery(this._gl(OPN.createQuery), 'query'); } deleteQuery(o) { if (o) this._gl(OPN.deleteQuery, id(o)); }
    isQuery(o) { return !!o && o instanceof WebGLQuery; } getQuery() { return null; }
    getQueryParameter(q, p) { return this._gl(OPN.getQueryParameter, id(q), p); }
    createTransformFeedback() { return new WebGLTransformFeedback(this._gl(OPN.createTransformFeedback), 'tf'); }
    deleteTransformFeedback(o) { if (o) this._gl(OPN.deleteTransformFeedback, id(o)); } isTransformFeedback(o) { return !!o && o instanceof WebGLTransformFeedback; }
    fenceSync() { return new WebGLSync(this._gl(OPN.fenceSync)); }
    clientWaitSync(sy, flags) { return this._gl(OPN.clientWaitSync, sy ? sy._sid : 0, flags || 0); }
    waitSync() {} deleteSync(sy) { if (sy) this._gl(OPN.deleteSync, sy._sid); } isSync(sy) { return sy instanceof WebGLSync; }
    getSyncParameter(sy, p) { return this._gl(OPN.getSyncParameter, sy ? sy._sid : 0, p); }
    // bindings kept for getParameter
    bindFramebuffer(t, f) { if (t === 0x8CA8) this._bind[0x8CAA] = f || null; else { this._bind[0x8CA6] = f || null; if (t === 0x8D40) this._bind[0x8CAA] = f || null; } this._gl(OPN.bindFramebuffer, t, id(f)); }
    bindBuffer(t, b) { super.bindBuffer(t, b); if (t === 0x8A11) this._bind[0x8A28] = b || null; if (t === 0x88EB) this._bind[0x88ED] = b || null; if (t === 0x88EC) this._bind[0x88EF] = b || null; }
    bindTexture(t, x) { if (t === 0x8C1A) this._bind[0x8C1D] = x || null; else if (t === 0x806F) this._bind[0x806A] = x || null; this._gl(OPN.bindTexture, t, id(x)); if (t === 0x0DE1 || t === 0x8513) super.bindTexture(t, x); }
    // buffers with offsets
    bufferData(t, d, u, off, len) { if (typeof d === 'number' || d == null) return super.bufferData(t, d, u); super.bufferData(t, sub(d, off, len), u); }
    bufferSubData(t, dst, d, off, len) { super.bufferSubData(t, dst, sub(d, off, len)); }
    getBufferSubData(t, srcOff, dst, dstOff, len) { this._gl(OPN.getBufferSubData, t, srcOff, sub(dst, dstOff, len)); }
    // pictures: WebGL 2 forms (with width / height and a source or pixels) and the WebGL 1 ones
    texImage2D(t, l, ifmt, a, b, c, d, e, f, g) {
      if (arguments.length >= 9) {
        if (isSource(f)) { this._texSource(t, l, f, false, 0, 0, ifmt); return; }
        if (typeof f === 'number') { this._gl(OPN.texImage2D, t, l, ifmt, a, b, c, d, e, null); return; }   // (a PBO offset: storage only)
        this._gl(OPN.texImage2D, t, l, ifmt, a, b, c, d, e, f == null ? null : sub(f, g)); return;
      }
      if (arguments.length === 6 && isSource(c)) { this._texSource(t, l, c, false, 0, 0, ifmt === 0x1908 ? 0 : ifmt); return; }
      super.texImage2D(...arguments);
    }
    texSubImage2D(t, l, x, y, a, b, c, d, e, f) {
      if (arguments.length >= 9) {
        if (isSource(e)) { this._texSource(t, l, e, true, x, y); return; }
        if (typeof e === 'number') return;
        this._gl(OPN.texSubImage2D, t, l, x, y, a, b, c, d, sub(e, f)); return;
      }
      super.texSubImage2D(...arguments);
    }
    texImage3D(t, l, ifmt, w, h, dp, border, fmt, type, src, off) {
      if (isSource(src)) return;   // pictures into array / 3D textures: not yet
      this._gl(OPN.texImage3D, t, l, ifmt, w, h, dp, border, fmt, type, typeof src === 'number' || src == null ? null : sub(src, off));
    }
    texSubImage3D(t, l, x, y, z, w, h, dp, fmt, type, src, off) { if (src && !isSource(src) && typeof src !== 'number') this._gl(OPN.texSubImage3D, t, l, x, y, z, w, h, dp, fmt, type, sub(src, off)); }
    compressedTexImage3D() {} compressedTexSubImage3D() {}
    readPixels(x, y, w, h, f, t, d, off) { if (typeof d === 'number') return; super.readPixels(x, y, w, h, f, t, sub(d, off)); }
    // uniforms: offsets / lengths, unsigned ints, non-square matrices
    uniform1fv(l, v, o, n) { super.uniform1fv(l, sub(v, o, n)); } uniform2fv(l, v, o, n) { super.uniform2fv(l, sub(v, o, n)); }
    uniform3fv(l, v, o, n) { super.uniform3fv(l, sub(v, o, n)); } uniform4fv(l, v, o, n) { super.uniform4fv(l, sub(v, o, n)); }
    uniform1iv(l, v, o, n) { super.uniform1iv(l, sub(v, o, n)); } uniform2iv(l, v, o, n) { super.uniform2iv(l, sub(v, o, n)); }
    uniform3iv(l, v, o, n) { super.uniform3iv(l, sub(v, o, n)); } uniform4iv(l, v, o, n) { super.uniform4iv(l, sub(v, o, n)); }
    uniformMatrix2fv(l, t, v, o, n) { super.uniformMatrix2fv(l, t, sub(v, o, n)); } uniformMatrix3fv(l, t, v, o, n) { super.uniformMatrix3fv(l, t, sub(v, o, n)); }
    uniformMatrix4fv(l, t, v, o, n) { super.uniformMatrix4fv(l, t, sub(v, o, n)); }
    uniform1uiv(l, v, o, n) { if (l) this._gl(OPN.uniformuiv, 1, l._loc, new Uint32Array(sub(v, o, n))); } uniform2uiv(l, v, o, n) { if (l) this._gl(OPN.uniformuiv, 2, l._loc, new Uint32Array(sub(v, o, n))); }
    uniform3uiv(l, v, o, n) { if (l) this._gl(OPN.uniformuiv, 3, l._loc, new Uint32Array(sub(v, o, n))); } uniform4uiv(l, v, o, n) { if (l) this._gl(OPN.uniformuiv, 4, l._loc, new Uint32Array(sub(v, o, n))); }
    uniformMatrix2x3fv(l, t, v, o, n) { if (l) this._gl(OPN.uniformMatrixNMv, 2, 3, l._loc, t ? 1 : 0, new Float32Array(sub(v, o, n))); }
    uniformMatrix2x4fv(l, t, v, o, n) { if (l) this._gl(OPN.uniformMatrixNMv, 2, 4, l._loc, t ? 1 : 0, new Float32Array(sub(v, o, n))); }
    uniformMatrix3x2fv(l, t, v, o, n) { if (l) this._gl(OPN.uniformMatrixNMv, 3, 2, l._loc, t ? 1 : 0, new Float32Array(sub(v, o, n))); }
    uniformMatrix3x4fv(l, t, v, o, n) { if (l) this._gl(OPN.uniformMatrixNMv, 3, 4, l._loc, t ? 1 : 0, new Float32Array(sub(v, o, n))); }
    uniformMatrix4x2fv(l, t, v, o, n) { if (l) this._gl(OPN.uniformMatrixNMv, 4, 2, l._loc, t ? 1 : 0, new Float32Array(sub(v, o, n))); }
    uniformMatrix4x3fv(l, t, v, o, n) { if (l) this._gl(OPN.uniformMatrixNMv, 4, 3, l._loc, t ? 1 : 0, new Float32Array(sub(v, o, n))); }
    vertexAttribI4iv(i, v) { this._gl(OPN.vertexAttribIv, 0, i, new Int32Array(v)); } vertexAttribI4uiv(i, v) { this._gl(OPN.vertexAttribIv, 1, i, new Uint32Array(v)); }
    vertexAttribIPointer(i, s2, t, st, off) { this._gl(OPN.vertexAttribIPointer, i, s2, t, st, off); }
    // uniform blocks
    getUniformBlockIndex(p, n) { return this._gl(OPN.getUniformBlockIndex, id(p), String(n)); }
    getActiveUniformBlockParameter(p, b, n) { const r = this._gl(OPN.getActiveUniformBlockParameter, id(p), b, n); return Array.isArray(r) ? new Uint32Array(r) : r; }
    getActiveUniformBlockName(p, b) { return this._gl(OPN.getActiveUniformBlockName, id(p), b); }
    getUniformIndices(p, names) { return this._gl(OPN.getUniformIndices, id(p), Array.from(names, String)); }
    getActiveUniforms(p, idx, n) { return this._gl(OPN.getActiveUniforms, id(p), Array.from(idx), n); }
    // drawing
    drawBuffers(b) { this._gl(OPN.drawBuffers, Array.from(b)); }
    readBuffer(s2) { this._gl(OPN.readBuffer, s2); }
    drawRangeElements(m, s2, e, c, t, o) { this._gl(OPN.drawRangeElements, m, s2, e, c, t, o); this._dirty(); }
    drawArraysInstanced(m, f, c, n) { this._gl(OPN.drawArraysInstanced, m, f, c, n); this._dirty(); }
    drawElementsInstanced(m, c, t, o, n) { this._gl(OPN.drawElementsInstanced, m, c, t, o, n); this._dirty(); }
    clearBufferfv(b, d, v, o) { this._gl(OPN.clearBufferv, 0, b, d, new Float32Array(sub(v, o))); this._dirty(); }
    clearBufferiv(b, d, v, o) { this._gl(OPN.clearBufferv, 1, b, d, new Int32Array(sub(v, o))); this._dirty(); }
    clearBufferuiv(b, d, v, o) { this._gl(OPN.clearBufferv, 2, b, d, new Uint32Array(sub(v, o))); this._dirty(); }
    invalidateFramebuffer() {} invalidateSubFramebuffer() {}
    getFragDataLocation(p, n) { return this._gl(OPN.getFragDataLocation, id(p), String(n)); }
    getIndexedParameter(t, i) { return this._gl(OPN.getIndexedParameter, t, i); }
    getSamplerParameter(s2, p) { return this._gl(OPN.getSamplerParameter, id(s2), p); }
    getInternalformatParameter(t, f, p) { return new Int32Array(this._gl(OPN.getInternalformatParameter, t, f, p)); }
    transformFeedbackVaryings(p, v, m) { this._gl(OPN.transformFeedbackVaryings, id(p), Array.from(v, String), m); }
    getTransformFeedbackVarying(p, i) { const o = this._gl(OPN.getTransformFeedbackVarying, id(p), i); return o ? new WebGLActiveInfo(o) : null; }
  }
  for (const n of SIMPLE2) {
    if (WebGL2RenderingContext.prototype.hasOwnProperty(n)) continue;
    const op = OPN[n];
    WebGL2RenderingContext.prototype[n] = function (...a) { return G.__N.gl(this._c, op, ...a.map(val)); };
  }
  for (const k of Object.keys(GLC2)) { WebGL2RenderingContext.prototype[k] = GLC2[k]; WebGL2RenderingContext[k] = GLC2[k]; }
  for (const k of Object.keys(GLC)) { WebGL2RenderingContext[k] = GLC[k]; }
  G.WebGL2RenderingContext = WebGL2RenderingContext; G.WebGLSampler = WebGLSampler; G.WebGLQuery = WebGLQuery;
  G.WebGLTransformFeedback = WebGLTransformFeedback; G.WebGLSync = WebGLSync; G.WebGLVertexArrayObject = WebGLVertexArrayObject;
  G.__ppMakeWebGL2 = (canvas, attrs) => { const g = new WebGL2RenderingContext(canvas, attrs); return g._c ? g : null; };

})();
