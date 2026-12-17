#pragma once
// Shared GLES helpers for the renderer's GL users (map renderer, map composer).
// Include after gles_functions.hpp so the gl* names resolve through the EGL table.

#include <EGL/egl.h>

#include <string_view>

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
    enum class Pass { Map, Ui };

    explicit GlStateGuard(Pass pass = Pass::Map) : ui_(pass == Pass::Ui) {
        glGetIntegerv(GL_FRAMEBUFFER_BINDING, &framebuffer_);
        glGetIntegerv(GL_VIEWPORT, viewport_);
        glGetIntegerv(GL_SCISSOR_BOX, scissor_box_);
        glGetIntegerv(GL_CURRENT_PROGRAM, &program_);
        glGetIntegerv(GL_ACTIVE_TEXTURE, &active_texture_);
        for (GLuint i = 0; i < (ui_ ? 4u : 1u); ++i) {
            glActiveTexture(GL_TEXTURE0 + i);
            glGetIntegerv(GL_TEXTURE_BINDING_2D, &textures_[i]);
        }
        glActiveTexture(GL_TEXTURE0);
        glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &array_buffer_);
        glGetFloatv(GL_COLOR_CLEAR_VALUE, clear_color_);
        glGetIntegerv(GL_PACK_ALIGNMENT, &pack_alignment_);
        glGetIntegerv(GL_UNPACK_ALIGNMENT, &unpack_alignment_);
        scissor_ = glIsEnabled(GL_SCISSOR_TEST);
        blend_ = glIsEnabled(GL_BLEND);
        depth_ = glIsEnabled(GL_DEPTH_TEST);
        if (ui_) {
            const auto* version = reinterpret_cast<const char*>(glGetString(GL_VERSION));
            if (version && std::string_view(version).starts_with("OpenGL ES 3.")) {
                bind_sampler_ = reinterpret_cast<BindSampler>(eglGetProcAddress("glBindSampler"));
                if (bind_sampler_) {
                    for (GLuint unit = 0; unit < 2; ++unit) {
                        glActiveTexture(GL_TEXTURE0 + unit);
                        glGetIntegerv(sampler_binding, &samplers_[unit]);
                        bind_sampler_(unit, 0);
                    }
                    glActiveTexture(GL_TEXTURE0);
                }
                es3_ = true;
                const auto gen = reinterpret_cast<GenVertexArrays>(eglGetProcAddress("glGenVertexArrays"));
                bind_vao_ = reinterpret_cast<BindVertexArray>(eglGetProcAddress("glBindVertexArray"));
                delete_vao_ = reinterpret_cast<DeleteVertexArrays>(eglGetProcAddress("glDeleteVertexArrays"));
                if (gen && bind_vao_ && delete_vao_) {
                    glGetIntegerv(vertex_array_binding, &previous_vao_);
                    gen(1, &vao_);
                    if (vao_) bind_vao_(vao_);
                }
                discard_ = glIsEnabled(rasterizer_discard);
                glDisable(rasterizer_discard);
                glGetIntegerv(read_framebuffer_binding, &read_framebuffer_);
                for (auto& buffer : pixel_buffers_) {
                    glGetIntegerv(buffer.binding, &buffer.saved);
                    glBindBuffer(buffer.target, 0);
                }
                for (auto& parameter : pixel_store_) {
                    glGetIntegerv(parameter.name, &parameter.saved);
                    glPixelStorei(parameter.name, 0);
                }
            }
        }
        if (!es3_) for (GLuint i = 0; i < 2; ++i) SaveAttribute(i);
    }
    bool Ready() const { return !es3_ || (bind_sampler_ && vao_); }

    ~GlStateGuard() {
        if (vao_) {
            bind_vao_(GLuint(previous_vao_));
            delete_vao_(1, &vao_);
        }
        if (!es3_) for (GLuint i = 0; i < 2; ++i) RestoreAttribute(i);
        for (GLuint i = 0; i < 4; ++i) {
            glActiveTexture(GL_TEXTURE0 + i);
            glBindTexture(GL_TEXTURE_2D, GLuint(textures_[i]));
        }
        glBindFramebuffer(GL_FRAMEBUFFER, GLuint(framebuffer_));
        if (es3_) {
            if (bind_sampler_) {
                for (GLuint unit = 0; unit < 2; ++unit) bind_sampler_(unit, GLuint(samplers_[unit]));
            }
            glBindFramebuffer(read_framebuffer, GLuint(read_framebuffer_));
            Toggle(rasterizer_discard, discard_);
            for (const auto& buffer : pixel_buffers_) glBindBuffer(buffer.target, GLuint(buffer.saved));
            for (const auto& parameter : pixel_store_) glPixelStorei(parameter.name, parameter.saved);
        }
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
    // GLES 3 tokens are named locally because Switch builds with GLES 2 headers.
    static constexpr GLenum rasterizer_discard = 0x8C89;
    static constexpr GLenum read_framebuffer = 0x8CA8;
    static constexpr GLenum read_framebuffer_binding = 0x8CAA;
    struct PixelBuffer {
        GLenum target, binding;
        GLint saved = 0;
    };
    PixelBuffer pixel_buffers_[2]{
        {0x88EB, 0x88ED}, // GL_PIXEL_PACK_BUFFER, GL_PIXEL_PACK_BUFFER_BINDING
        {0x88EC, 0x88EF}, // GL_PIXEL_UNPACK_BUFFER, GL_PIXEL_UNPACK_BUFFER_BINDING
    };
    struct PixelStore {
        GLenum name;
        GLint saved = 0;
    };
    PixelStore pixel_store_[6]{
        {0x0D02}, {0x0D03}, {0x0D04}, // GL_PACK_ROW_LENGTH, SKIP_ROWS, SKIP_PIXELS
        {0x0CF2}, {0x0CF3}, {0x0CF4}, // GL_UNPACK_ROW_LENGTH, SKIP_ROWS, SKIP_PIXELS
    };
    static constexpr GLenum vertex_array_binding = 0x85B5; // GL_VERTEX_ARRAY_BINDING
    using GenVertexArrays = void (GL_APIENTRY *)(GLsizei, GLuint*);
    using BindVertexArray = void (GL_APIENTRY *)(GLuint);
    using DeleteVertexArrays = void (GL_APIENTRY *)(GLsizei, const GLuint*);
    BindVertexArray bind_vao_ = nullptr;
    DeleteVertexArrays delete_vao_ = nullptr;
    GLuint vao_ = 0;
    GLint previous_vao_ = 0;

    const bool ui_;
    using BindSampler = void (GL_APIENTRY *)(GLuint, GLuint);
    static constexpr GLenum sampler_binding = 0x8919; // GL_SAMPLER_BINDING
    BindSampler bind_sampler_ = nullptr;
    GLint samplers_[2]{};
    bool es3_ = false;
    GLboolean discard_ = GL_FALSE;
    GLint read_framebuffer_ = 0;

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
    GLint textures_[4]{}, array_buffer_ = 0, pack_alignment_ = 4, unpack_alignment_ = 4;
    GLfloat clear_color_[4]{};
    GLboolean scissor_ = GL_FALSE, blend_ = GL_FALSE, depth_ = GL_FALSE;
    Attribute attributes_[2];
};

}  // namespace aoe2::renderer::gles
