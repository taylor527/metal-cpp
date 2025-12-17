// Shaders.metal - Rainbow Jellyfish
#include <metal_stdlib>
using namespace metal;

struct Uniforms {
    float time;
    float2 resolution;
};

struct Particle {
    float2 position;
    float4 color;
};

// HSV to RGB conversion
float3 hsv2rgb(float3 c) {
    float4 K = float4(1.0, 2.0 / 3.0, 1.0 / 3.0, 3.0);
    float3 p = abs(fract(c.xxx + K.xyz) * 6.0 - K.www);
    return c.z * mix(K.xxx, clamp(p - K.xxx, 0.0, 1.0), c.y);
}

// Compute shader to calculate particle positions
kernel void computeParticles(device Particle *particles [[buffer(0)]],
                             constant Uniforms &uniforms [[buffer(1)]],
                             uint id [[thread_position_in_grid]]) {
    float t = uniforms.time;
    float2 resolution = uniforms.resolution;
    
    float i_val = float(id + 1);
    float y_val = i_val / 345.0;
    float x_val = y_val;
    
    if (y_val < 11.0) {
        int xorVal = int(floor(x_val)) ^ 8;
        x_val = 6.0 + sin(float(xorVal)) * 6.0;
    } else {
        x_val = x_val / 5.0 + cos(x_val / 2.0);
    }
    
    float e_val = y_val / 7.0 - 13.0;
    
    float k = x_val * cos(i_val - t / 4.0);
    float d = sqrt(k * k + e_val * e_val) + sin(e_val / 4.0 + t) / 2.0;
    float q = y_val * k / d * (3.0 + sin(d * 2.0 + y_val / 2.0 - t * 4.0));
    float c = d / 2.0 + 1.0 - t / 2.0;
    
    // Calculate relative coordinates
    float relX = q + 60.0 * cos(c) + 200.0;
    float relY = 400.0 - (q * sin(c) + d * 29.0 - 170.0);
    
    // Scale factor
    float scale_factor = min(resolution.x, resolution.y) / 900.0 * .8;
    float2 center_offset = (resolution - 900.0 * scale_factor) * .5;
    
    // Convert to screen coordinates
    float2 screenPos;
    screenPos.x = (relX * 900.0 / 400.0) * scale_factor + center_offset.x;
    screenPos.y = (relY * 900.0 / 400.0) * scale_factor + center_offset.y;
    
    // Convert to NDC (-1 to 1)
    float2 ndc;
    ndc.x = (screenPos.x / resolution.x) * 2.0 - 1.0;
    ndc.y = (screenPos.y / resolution.y) * 2.0 - 1.0;
    
    particles[id].position = ndc;
    
    // Calculate HSV color
    float color_time = t * .3;
    float N = 10000.0;
    float hue = fmod((i_val / N + color_time * .1 + sin(d * .2) * .1), 1.0);
    if (hue < 0.0) hue += 1.0;
    float saturation = .7 + .3 * sin(color_time * 2.0 + d * .1);
    float value = .8 + .2 * sin(color_time * 3.0 + d * .05);
    
    float3 rgb = hsv2rgb(float3(hue, saturation, value));
    particles[id].color = float4(rgb, 1.0);
}

// Vertex shader for rendering particles
struct VertexOut {
    float4 position [[position]];
    float4 color;
    float pointSize [[point_size]];
};

vertex VertexOut vertexMain(device const Particle *particles [[buffer(0)]],
                            uint vertexID [[vertex_id]]) {
    VertexOut out;
    out.position = float4(particles[vertexID].position, 0.0, 1.0);
    out.color = particles[vertexID].color;
    out.pointSize = 3.0; // Point size for glow effect
    return out;
}

fragment float4 fragmentMain(VertexOut in [[stage_in]],
                             float2 pointCoord [[point_coord]]) {
    // Create soft circular point with glow
    float dist = length(pointCoord - float2(.5));
    float alpha = 1.0 - smoothstep(0.0, .5, dist);
    
    return float4(in.color.rgb, in.color.a * alpha);
}
