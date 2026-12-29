layout(binding=26) uniform sampler3D visibility;
// The eight neighbours of the midpoint include every brick touched by
// these eight steps, including the half-voxel trilinear footprint. Even
// the longest off-axis phase ray spans < 3.94 cells on either side.
// The mask occupies only the first eighth of each scratch dimension.
bool emptySegment(vec3 midpoint){
    vec3 dims=vec3(textureSize(visibility,0));
    vec3 coord=clamp(midpoint/8.,vec3(.5),dims/8.-.5);
    return textureLod(visibility,coord/dims,0).r==0.;
}
