#ifdef ALIA_COMPILE_GFX_BACKEND_OPENGL

#include "ogl_ops.hpp"

#include <cstdlib>
#include <algorithm>
#include <iterator>
#include <string>

namespace alia {

    PFNGLCREATESHADERPROC ogl_s_glCreateShader = nullptr;
    PFNGLSHADERSOURCEPROC ogl_s_glShaderSource = nullptr;
    PFNGLCOMPILESHADERPROC ogl_s_glCompileShader = nullptr;
    PFNGLGETSHADERIVPROC ogl_s_glGetShaderiv = nullptr;
    PFNGLGETSHADERINFOLOGPROC ogl_s_glGetShaderInfoLog = nullptr;
    PFNGLDELETESHADERPROC ogl_s_glDeleteShader = nullptr;
    PFNGLCREATEPROGRAMPROC ogl_s_glCreateProgram = nullptr;
    PFNGLATTACHSHADERPROC ogl_s_glAttachShader = nullptr;
    PFNGLBINDATTRIBLOCATIONPROC ogl_s_glBindAttribLocation = nullptr;
    PFNGLLINKPROGRAMPROC ogl_s_glLinkProgram = nullptr;
    PFNGLGETPROGRAMIVPROC ogl_s_glGetProgramiv = nullptr;
    PFNGLGETPROGRAMINFOLOGPROC ogl_s_glGetProgramInfoLog = nullptr;
    PFNGLDELETEPROGRAMPROC ogl_s_glDeleteProgram = nullptr;
    PFNGLUSEPROGRAMPROC ogl_s_glUseProgram = nullptr;
    PFNGLGETUNIFORMLOCATIONPROC ogl_s_glGetUniformLocation = nullptr;
    PFNGLGETACTIVEUNIFORMPROC ogl_s_glGetActiveUniform = nullptr;
    PFNGLUNIFORM1FPROC ogl_s_glUniform1f = nullptr;
    PFNGLUNIFORM2FPROC ogl_s_glUniform2f = nullptr;
    PFNGLUNIFORM3FPROC ogl_s_glUniform3f = nullptr;
    PFNGLUNIFORM4FPROC ogl_s_glUniform4f = nullptr;
    PFNGLUNIFORM1IPROC ogl_s_glUniform1i = nullptr;
    PFNGLUNIFORM2IPROC ogl_s_glUniform2i = nullptr;
    PFNGLUNIFORM3IPROC ogl_s_glUniform3i = nullptr;
    PFNGLUNIFORM4IPROC ogl_s_glUniform4i = nullptr;
    PFNGLUNIFORMMATRIX4FVPROC ogl_s_glUniformMatrix4fv = nullptr;
    PFNGLACTIVETEXTUREPROC ogl_s_glActiveTexture = nullptr;
    PFNGLENABLEVERTEXATTRIBARRAYPROC ogl_s_glEnableVertexAttribArray = nullptr;
    PFNGLDISABLEVERTEXATTRIBARRAYPROC ogl_s_glDisableVertexAttribArray = nullptr;
    PFNGLVERTEXATTRIBPOINTERPROC ogl_s_glVertexAttribPointer = nullptr;

    namespace {

        constexpr GLuint attr_position = 0;
        constexpr GLuint attr_color = 1;
        constexpr GLuint attr_tex_coord = 2;
        constexpr GLuint attr_normal = 3;

        const shader_program_source *select_source(const shader_program_desc &desc) {
            for (const auto &src : desc.sources) {
                if (src.backend == gfx_backend::opengl)
                    return &src;
            }
            for (const auto &src : desc.sources) {
                if (src.backend == gfx_backend::auto_)
                    return &src;
            }
            return nullptr;
        }

        std::string shader_log(GLuint shader) {
            GLint length = 0;
            ogl_s_glGetShaderiv(shader, GL_INFO_LOG_LENGTH, &length);
            if (length <= 1)
                return {};
            std::string log(static_cast<std::size_t>(length), '\0');
            ogl_s_glGetShaderInfoLog(shader, length, nullptr, log.data());
            return log;
        }

        std::string program_log(GLuint program) {
            GLint length = 0;
            ogl_s_glGetProgramiv(program, GL_INFO_LOG_LENGTH, &length);
            if (length <= 1)
                return {};
            std::string log(static_cast<std::size_t>(length), '\0');
            ogl_s_glGetProgramInfoLog(program, length, nullptr, log.data());
            return log;
        }

        // Wraps the vertex shader's main() so that alia can mirror its output when
        // rendering into a texture.
        std::string add_y_flip(std::string_view source) {
            // Directives must follow #version, which fixes the meaning of #line.
            std::size_t insert_at = 0;
            int version = 110;
            if (const auto found = source.find("#version"); found != std::string_view::npos) {
                version = std::atoi(source.data() + found + 8);
                const auto end = source.find('\n', found);
                insert_at = end == std::string_view::npos ? source.size() : end + 1;
            }
            const auto next_line = 1 + std::count(source.begin(), source.begin() + insert_at, '\n');

            std::string result(source.substr(0, insert_at));
            result += "#define main alia_user_main\n#line ";
            result += std::to_string(version >= 330 ? next_line : next_line - 1);
            result += '\n';
            result += source.substr(insert_at);
            result += "\n#undef main\n"
                      "uniform float alia_y_flip;\n"
                      "void main() {\n"
                      "    alia_user_main();\n"
                      "    gl_Position.y *= alia_y_flip;\n"
                      "}\n";
            return result;
        }

        GLuint compile_shader(const shader_stage_source &source, shader_type type, std::string_view program_name) {
            const GLenum gl_type = type == shader_type::vertex ? GL_VERTEX_SHADER : GL_FRAGMENT_SHADER;
            const GLuint shader = ogl_s_glCreateShader(gl_type);
            if (!shader)
                throw shader_error("OpenGL shader compile failed: glCreateShader returned 0");

            const std::string source_text =
                type == shader_type::vertex ? add_y_flip(source.source) : std::string(source.source);
            const GLchar *source_ptr = source_text.c_str();
            const GLint source_len = static_cast<GLint>(source_text.size());
            ogl_s_glShaderSource(shader, 1, &source_ptr, &source_len);
            ogl_s_glCompileShader(shader);

            GLint compiled = GL_FALSE;
            ogl_s_glGetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
            if (!compiled) {
                const std::string name = detail::shader_stage_debug_name(program_name, type);
                std::string message = "OpenGL shader compile failed for " + name;
                const std::string log = shader_log(shader);
                if (!log.empty())
                    message += ":\n" + log;
                ogl_s_glDeleteShader(shader);
                throw shader_error(message);
            }
            return shader;
        }

        shader_constant_value_type uniform_constant_type(GLenum type, std::string_view name) {
            switch (type) {
            case GL_FLOAT:      return shader_constant_value_type::float_1;
            case GL_FLOAT_VEC2: return shader_constant_value_type::float_2;
            case GL_FLOAT_VEC3: return shader_constant_value_type::float_3;
            case GL_FLOAT_VEC4: return shader_constant_value_type::float_4;
            case GL_INT:        return shader_constant_value_type::int_1;
            case GL_INT_VEC2:   return shader_constant_value_type::int_2;
            case GL_INT_VEC3:   return shader_constant_value_type::int_3;
            case GL_INT_VEC4:   return shader_constant_value_type::int_4;
            case GL_FLOAT_MAT4: return shader_constant_value_type::matrix_4x4;
            default:
                throw shader_error(
                    "OpenGL shader constant '" + std::string(name) + "' has an unsupported declared type"
                );
            }
        }

        void apply_constant(const ogl_stored_shader_constant &c) {
            const GLint loc = static_cast<GLint>(c.slot.location);
            switch (c.type) {
            case shader_constant_value_type::float_1: ogl_s_glUniform1f(loc, c.floats[0]); break;
            case shader_constant_value_type::float_2: ogl_s_glUniform2f(loc, c.floats[0], c.floats[1]); break;
            case shader_constant_value_type::float_3:
                ogl_s_glUniform3f(loc, c.floats[0], c.floats[1], c.floats[2]);
                break;
            case shader_constant_value_type::float_4:
                ogl_s_glUniform4f(loc, c.floats[0], c.floats[1], c.floats[2], c.floats[3]);
                break;
            case shader_constant_value_type::int_1: ogl_s_glUniform1i(loc, c.ints[0]); break;
            case shader_constant_value_type::int_2: ogl_s_glUniform2i(loc, c.ints[0], c.ints[1]); break;
            case shader_constant_value_type::int_3: ogl_s_glUniform3i(loc, c.ints[0], c.ints[1], c.ints[2]); break;
            case shader_constant_value_type::int_4:
                ogl_s_glUniform4i(loc, c.ints[0], c.ints[1], c.ints[2], c.ints[3]);
                break;
            case shader_constant_value_type::matrix_4x4:
                ogl_s_glUniformMatrix4fv(loc, 1, GL_FALSE, c.floats.data());
                break;
            }
        }

        void bind_texture_unit(int unit, texture_handle *texture) {
            auto *value = texture ? as_ogl_texture(texture) : nullptr;
            ogl_s_glActiveTexture(static_cast<GLenum>(GL_TEXTURE0 + unit));
            if (!value) {
                glBindTexture(GL_TEXTURE_2D, 0);
                glBindTexture(GL_TEXTURE_CUBE_MAP, 0);
            } else {
                glBindTexture(value->target, value->tex_id);
                glBindTexture(value->target == GL_TEXTURE_2D ? GL_TEXTURE_CUBE_MAP : GL_TEXTURE_2D, 0);
            }
        }

    } // namespace

    shader_program_handle *ogl_create_shader_program(device_handle *, const shader_program_desc &desc) {
        const shader_program_source *source = select_source(desc);
        if (!source)
            throw shader_error("OpenGL shader program has no source for the opengl backend");
        if (!source->vertex.bytecode.empty() || !source->pixel.bytecode.empty())
            throw shader_error("OpenGL 2.x shader programs do not support backend bytecode; provide source text");

        GLuint vertex_shader = 0;
        GLuint pixel_shader = 0;
        try {
            vertex_shader = compile_shader(source->vertex, shader_type::vertex, desc.debug_name);
            pixel_shader = compile_shader(source->pixel, shader_type::pixel, desc.debug_name);
        } catch (...) {
            if (vertex_shader)
                ogl_s_glDeleteShader(vertex_shader);
            if (pixel_shader)
                ogl_s_glDeleteShader(pixel_shader);
            throw;
        }
        const GLuint program_id = ogl_s_glCreateProgram();
        if (!program_id) {
            ogl_s_glDeleteShader(vertex_shader);
            ogl_s_glDeleteShader(pixel_shader);
            throw shader_error("OpenGL shader link failed: glCreateProgram returned 0");
        }

        ogl_s_glAttachShader(program_id, vertex_shader);
        ogl_s_glAttachShader(program_id, pixel_shader);
        ogl_s_glBindAttribLocation(program_id, attr_position, "a_position");
        ogl_s_glBindAttribLocation(program_id, attr_color, "a_color");
        ogl_s_glBindAttribLocation(program_id, attr_tex_coord, "a_tex_coord");
        ogl_s_glBindAttribLocation(program_id, attr_normal, "a_normal");
        for (int slot = 0; slot != max_instance_attributes; ++slot) {
            const std::string name = "a_instance" + std::to_string(slot);
            ogl_s_glBindAttribLocation(program_id, static_cast<GLuint>(4 + slot), name.c_str());
        }
        ogl_s_glLinkProgram(program_id);

        ogl_s_glDeleteShader(vertex_shader);
        ogl_s_glDeleteShader(pixel_shader);

        GLint linked = GL_FALSE;
        ogl_s_glGetProgramiv(program_id, GL_LINK_STATUS, &linked);
        if (!linked) {
            std::string message = "OpenGL shader link failed";
            const std::string log = program_log(program_id);
            if (!log.empty())
                message += ":\n" + log;
            ogl_s_glDeleteProgram(program_id);
            throw shader_error(message);
        }

        auto *program = new ogl_shader_program;
        program->program = program_id;
        program->y_flip_location = ogl_s_glGetUniformLocation(program->program, "alia_y_flip");
        return program;
    }

    void ogl_destroy_shader_program(shader_program_handle *h) {
        auto *program = as_ogl_shader_program(h);
        if (program->program)
            ogl_s_glDeleteProgram(program->program);
        delete program;
    }

    shader_constant_slot
    ogl_shader_lookup_constant(shader_program_handle *h, std::string_view name, shader_type stage, std::optional<shader_register>) {
        auto *program = as_ogl_shader_program(h);
        const std::string uniform_name(name);
        const GLint location = ogl_s_glGetUniformLocation(program->program, uniform_name.c_str());
        if (location < 0)
            return {};
        if (name.find('[') != std::string_view::npos || name.find('.') != std::string_view::npos)
            throw shader_error("OpenGL shader constant '" + uniform_name + "': arrays and structs are not supported");

        GLint count = 0;
        GLint max_name_length = 0;
        ogl_s_glGetProgramiv(program->program, GL_ACTIVE_UNIFORMS, &count);
        ogl_s_glGetProgramiv(program->program, GL_ACTIVE_UNIFORM_MAX_LENGTH, &max_name_length);
        std::string active_name(static_cast<std::size_t>(std::max(max_name_length, 1)), '\0');
        for (GLint i = 0; i < count; ++i) {
            GLsizei length = 0;
            GLint size = 0;
            GLenum type = 0;
            ogl_s_glGetActiveUniform(
                program->program,
                static_cast<GLuint>(i),
                static_cast<GLsizei>(active_name.size()),
                &length,
                &size,
                &type,
                active_name.data()
            );
            const std::string_view reflected_name(active_name.data(), static_cast<std::size_t>(length));
            if (reflected_name != name && reflected_name != uniform_name + "[0]")
                continue;
            if (size > 1 || reflected_name.find('[') != std::string_view::npos)
                throw shader_error("OpenGL shader constant '" + uniform_name + "': arrays are not supported");
            return {true, stage, location, uniform_constant_type(type, name)};
        }
        throw shader_error("OpenGL shader constant '" + uniform_name + "': uniform reflection failed");
    }

    void ogl_shader_set_constant(
        shader_program_handle *h, const shader_constant_slot &slot, const shader_constant_payload &payload
    ) {
        auto *program = as_ogl_shader_program(h);
        auto it = std::find_if(
            program->stored_constants.begin(),
            program->stored_constants.end(),
            [&](const ogl_stored_shader_constant &c) { return c.slot.location == slot.location; }
        );
        if (it == program->stored_constants.end()) {
            program->stored_constants.push_back({});
            it = std::prev(program->stored_constants.end());
        }

        it->slot = slot;
        it->type = payload.type;
        it->floats.assign(payload.floats.begin(), payload.floats.end());
        it->ints.assign(payload.ints.begin(), payload.ints.end());
    }

    shader_sampler_slot
    ogl_shader_lookup_sampler(shader_program_handle *h, std::string_view name, shader_type stage, int unit) {
        auto *program = as_ogl_shader_program(h);
        const std::string uniform_name(name);
        const GLint location = ogl_s_glGetUniformLocation(program->program, uniform_name.c_str());
        if (location < 0)
            return {};

        auto it = std::find_if(
            program->stored_samplers.begin(),
            program->stored_samplers.end(),
            [&](const ogl_stored_shader_sampler &sampler) { return sampler.location == location; }
        );
        if (it == program->stored_samplers.end())
            program->stored_samplers.push_back({location, unit, nullptr});
        else
            *it = {location, unit, nullptr};
        return {true, stage, location, unit};
    }

    void ogl_shader_set_sampler(shader_program_handle *h, const shader_sampler_slot &slot, texture_handle *tex) {
        auto *program = as_ogl_shader_program(h);
        auto it = std::find_if(
            program->stored_samplers.begin(),
            program->stored_samplers.end(),
            [&](const ogl_stored_shader_sampler &sampler) { return sampler.location == slot.location; }
        );
        if (it == program->stored_samplers.end()) {
            program->stored_samplers.push_back({static_cast<GLint>(slot.location), slot.slot, tex});
        } else {
            it->unit = slot.slot;
            it->texture = tex;
        }
    }

    void ogl_apply_program_state(ogl_shader_program *program) {
        if (!program)
            return;
        ogl_s_glUseProgram(program->program);
        for (const auto &constant : program->stored_constants)
            apply_constant(constant);
        for (const auto &sampler : program->stored_samplers) {
            if (sampler.texture)
                bind_texture_unit(sampler.unit, sampler.texture);
            ogl_s_glUniform1i(sampler.location, sampler.unit);
        }
        ogl_s_glActiveTexture(GL_TEXTURE0);
    }

} // namespace alia

#endif // ALIA_COMPILE_GFX_BACKEND_OPENGL
