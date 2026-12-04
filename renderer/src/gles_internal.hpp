#pragma once
// Shared GLES helpers for the renderer's GL users (map renderer, map composer).
// Include after gles_functions.hpp so the gl* names resolve through the EGL table.

namespace aoe2::renderer::gles {

inline GLuint Compile(GLenum type, const char* source) {
    const GLuint shader = glCreateShader(type);
    glShaderSource(shader, 1, &source, nullptr);
    glCompileShader(shader);
    GLint ok = GL_FALSE;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (ok) return shader;
    glDeleteShader(shader);
    return 0;
}

inline GLuint Link(GLuint vertex, GLuint fragment) {
    const GLuint program = glCreateProgram();
    glAttachShader(program, vertex);
    glAttachShader(program, fragment);
    glBindAttribLocation(program, 0, "a_pos");
    glBindAttribLocation(program, 1, "a_uv");
    glLinkProgram(program);
    glDeleteShader(vertex);
    glDeleteShader(fragment);
    GLint ok = GL_FALSE;
    glGetProgramiv(program, GL_LINK_STATUS, &ok);
    if (ok) return program;
    glDeleteProgram(program);
    return 0;
}

// Saves and restores the GL state Render/ReadIndices touch, so a caller sharing the
// context (the presenter) finds its framebuffer, viewport, program, bindings and
// vertex attributes unchanged.
class GlStateGuard {
public:
    GlStateGuard() {
        glGetIntegerv(GL_FRAMEBUFFER_BINDING, &framebuffer_);
        glGetIntegerv(GL_VIEWPORT, viewport_);
        glGetIntegerv(GL_SCISSOR_BOX, scissor_box_);
        glGetIntegerv(GL_CURRENT_PROGRAM, &program_);
        glGetIntegerv(GL_ACTIVE_TEXTURE, &active_texture_);
        glActiveTexture(GL_TEXTURE0);
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &texture_);
        glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &array_buffer_);
        glGetFloatv(GL_COLOR_CLEAR_VALUE, clear_color_);
        glGetIntegerv(GL_PACK_ALIGNMENT, &pack_alignment_);
        glGetIntegerv(GL_UNPACK_ALIGNMENT, &unpack_alignment_);
        scissor_ = glIsEnabled(GL_SCISSOR_TEST);
        blend_ = glIsEnabled(GL_BLEND);
        depth_ = glIsEnabled(GL_DEPTH_TEST);
        for (GLuint i = 0; i < 2; ++i) SaveAttribute(i);
    }
    ~GlStateGuard() {
        for (GLuint i = 0; i < 2; ++i) RestoreAttribute(i);
        // The saved binding belongs to unit 0: restore it there, then clear units 1-3, then
        // put the caller's active unit back last.
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, GLuint(texture_));
        for (GLenum unit = GL_TEXTURE1; unit <= GL_TEXTURE3; ++unit) {
            glActiveTexture(unit);
            glBindTexture(GL_TEXTURE_2D, 0);
        }
        glBindFramebuffer(GL_FRAMEBUFFER, GLuint(framebuffer_));
        glViewport(viewport_[0], viewport_[1], viewport_[2], viewport_[3]);
        glScissor(scissor_box_[0], scissor_box_[1], scissor_box_[2], scissor_box_[3]);
        glUseProgram(GLuint(program_));
        glActiveTexture(GLenum(active_texture_));
        glBindBuffer(GL_ARRAY_BUFFER, GLuint(array_buffer_));
        glClearColor(clear_color_[0], clear_color_[1], clear_color_[2], clear_color_[3]);
        glPixelStorei(GL_PACK_ALIGNMENT, pack_alignment_);
        glPixelStorei(GL_UNPACK_ALIGNMENT, unpack_alignment_);
        Toggle(GL_SCISSOR_TEST, scissor_);
        Toggle(GL_BLEND, blend_);
        Toggle(GL_DEPTH_TEST, depth_);
    }

private:
    struct Attribute {
        GLint enabled = 0, size = 4, type = GL_FLOAT, normalized = 0, stride = 0, buffer = 0;
        void* pointer = nullptr;
    };
    static void Toggle(GLenum cap, GLboolean on) { on ? glEnable(cap) : glDisable(cap); }
    void SaveAttribute(GLuint i) {
        Attribute& a = attributes_[i];
        glGetVertexAttribiv(i, GL_VERTEX_ATTRIB_ARRAY_ENABLED, &a.enabled);
        glGetVertexAttribiv(i, GL_VERTEX_ATTRIB_ARRAY_SIZE, &a.size);
        glGetVertexAttribiv(i, GL_VERTEX_ATTRIB_ARRAY_TYPE, &a.type);
        glGetVertexAttribiv(i, GL_VERTEX_ATTRIB_ARRAY_NORMALIZED, &a.normalized);
        glGetVertexAttribiv(i, GL_VERTEX_ATTRIB_ARRAY_STRIDE, &a.stride);
        glGetVertexAttribiv(i, GL_VERTEX_ATTRIB_ARRAY_BUFFER_BINDING, &a.buffer);
        glGetVertexAttribPointerv(i, GL_VERTEX_ATTRIB_ARRAY_POINTER, &a.pointer);
    }
    void RestoreAttribute(GLuint i) {
        const Attribute& a = attributes_[i];
        glBindBuffer(GL_ARRAY_BUFFER, GLuint(a.buffer));
        glVertexAttribPointer(i, a.size, GLenum(a.type), GLboolean(a.normalized), a.stride, a.pointer);
        a.enabled ? glEnableVertexAttribArray(i) : glDisableVertexAttribArray(i);
    }

    GLint framebuffer_ = 0, viewport_[4]{}, scissor_box_[4]{}, program_ = 0, active_texture_ = GL_TEXTURE0;
    GLint texture_ = 0, array_buffer_ = 0, pack_alignment_ = 4, unpack_alignment_ = 4;
    GLfloat clear_color_[4]{};
    GLboolean scissor_ = GL_FALSE, blend_ = GL_FALSE, depth_ = GL_FALSE;
    Attribute attributes_[2];
};

}  // namespace aoe2::renderer::gles
