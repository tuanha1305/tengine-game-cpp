#version 450
// Bien the opaque: khong discard -> early-Z/LRZ hoat dong tren GPU mobile. Than: scene_body.glsl.
#extension GL_GOOGLE_include_directive : require
#define TE_OPAQUE 1
#include "scene_body.glsl"
