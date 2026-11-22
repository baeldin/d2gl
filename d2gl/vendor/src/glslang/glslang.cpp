/*
	glslang::getGLSLCode for D2GL: turns a RetroArch slang shader stage (Vulkan GLSL) into
	desktop GLSL for the given OpenGL version, and reports which samplers and uniform-block
	members it has.

	Upstream links this from a prebuilt vendor/lib/Release/glslang.lib whose source isn't
	published. This is a rewrite from that library's object code (glslang.obj in the .lib):
	the same glslang C API calls with the same input, link messages and SPIR-V target, the
	same SPIRV-Cross options, the same reflection, and the same error texts.

	- glslang: Vulkan 1.0 client, SPIR-V 1.5 target, default version 100, no profile,
	  default resource limits; link with SPV and Vulkan rules.
	- SPIRV-Cross: version = major/minor as "<major><minor>0", 420pack extension off (so
	  binding qualifiers are stripped on old versions), uniform buffers as plain uniforms;
	  every other option at its default.
	- uniforms: member name -> block instance name, for the push-constant block (the
	  resource's name, which SPIRV-Cross gives as the instance name for push constants) and
	  for every uniform buffer (get_name of the variable). D2GL looks them up as
	  "<instance>.<member>".
	- samplers: names of the sampled images, whose set and binding decorations are removed.
*/

#include <cstdint>
#include <glslang/glslang.h>

#include <glslang/Include/glslang_c_interface.h>
#include <glslang/Public/resource_limits_c.h>
#include <spirv_glsl.hpp>

namespace glslang {

static std::string getCompileDebugLog(glslang_shader_t* shader)
{
	return std::string(glslang_shader_get_info_log(shader)) + " | " + glslang_shader_get_info_debug_log(shader);
}

static std::string getLinkDebugLog(glslang_program_t* program)
{
	return std::string(glslang_program_get_info_log(program)) + " | " + glslang_program_get_info_debug_log(program);
}

uint32_t getVersionNumber(GLVersion version)
{
	return (uint32_t)std::stoi(std::to_string(version.major) + std::to_string(version.minor) + "0");
}

Result getGLSLCode(ShaderStage stage, GLVersion version, const std::string& source, const std::string& id)
{
	Result result;
	const glslang_stage_t glslang_stage = stage == ShaderStage::Vertex ? GLSLANG_STAGE_VERTEX : GLSLANG_STAGE_FRAGMENT;

	glslang_initialize_process();

	glslang_input_t input = {};
	input.language = GLSLANG_SOURCE_GLSL;
	input.stage = glslang_stage;
	input.client = GLSLANG_CLIENT_VULKAN;
	input.client_version = GLSLANG_TARGET_VULKAN_1_0;
	input.target_language = GLSLANG_TARGET_SPV;
	input.target_language_version = GLSLANG_TARGET_SPV_1_5;
	input.code = source.c_str();
	input.default_version = 100;
	input.default_profile = GLSLANG_NO_PROFILE;
	input.force_default_version_and_profile = false;
	input.forward_compatible = false;
	input.messages = GLSLANG_MSG_DEFAULT_BIT;
	input.resource = glslang_default_resource();

	glslang_shader_t* shader = glslang_shader_create(&input);

	if (!glslang_shader_preprocess(shader, &input)) {
		result.err_msg = "GLSL(" + id + ") preprocessing failed: " + getCompileDebugLog(shader);
		glslang_shader_delete(shader);
		glslang_finalize_process();
		return result;
	}

	if (!glslang_shader_parse(shader, &input)) {
		result.err_msg = "GLSL(" + id + ") parsing failed: " + getCompileDebugLog(shader);
		glslang_shader_delete(shader);
		glslang_finalize_process();
		return result;
	}

	glslang_program_t* program = glslang_program_create();
	glslang_program_add_shader(program, shader);

	if (!glslang_program_link(program, GLSLANG_MSG_SPV_RULES_BIT | GLSLANG_MSG_VULKAN_RULES_BIT)) {
		result.err_msg = "GLSL(" + id + ") linking failed: " + getLinkDebugLog(program);
		glslang_program_delete(program);
		glslang_shader_delete(shader);
		glslang_finalize_process();
		return result;
	}

	glslang_program_SPIRV_generate(program, glslang_stage);

	std::vector<uint32_t> spirv(glslang_program_SPIRV_get_size(program));
	glslang_program_SPIRV_get(program, spirv.data());

	const char* spirv_messages = glslang_program_SPIRV_get_messages(program);
	if (spirv_messages && *spirv_messages)
		result.err_msg = std::string(spirv_messages) + "\n";

	glslang_program_delete(program);
	glslang_shader_delete(shader);
	glslang_finalize_process();

	if (spirv.empty()) {
		result.err_msg = "GLSL(" + id + ") compiled program size <= 0";
		return result;
	}

	spirv_cross::CompilerGLSL glsl(spirv.data(), spirv.size());
	const spirv_cross::ShaderResources resources = glsl.get_shader_resources();

	for (const auto& block : resources.push_constant_buffers) {
		const auto& type = glsl.get_type(block.base_type_id);
		for (uint32_t i = 0; i < type.member_types.size(); i++)
			result.uniforms[glsl.get_member_name(type.self, i)] = block.name;
	}

	for (const auto& block : resources.uniform_buffers) {
		const auto& type = glsl.get_type(block.base_type_id);
		for (uint32_t i = 0; i < type.member_types.size(); i++)
			result.uniforms[glsl.get_member_name(type.self, i)] = glsl.get_name(block.id);
	}

	for (const auto& sampler : resources.sampled_images) {
		glsl.unset_decoration(sampler.id, spv::DecorationDescriptorSet);
		glsl.unset_decoration(sampler.id, spv::DecorationBinding);
		result.samplers.push_back(sampler.name);
	}

	spirv_cross::CompilerGLSL::Options options;
	options.version = getVersionNumber(version);
	options.enable_420pack_extension = false;
	options.emit_uniform_buffer_as_plain_uniforms = true;
	glsl.set_common_options(options);

	result.result = true;
	result.source = glsl.compile();

	return result;
}

}
