// Kept inside the entry body: comparison precision changes acceptance only.
#ifdef NATIVE_ALPHA_TEST
float a=o.a;float r=NATIVE_ALPHA_REFERENCE/255.0;
if(native_raster.z>0){a=floor(saturate(a)*native_raster.z)*255.0;r=(NATIVE_ALPHA_REFERENCE+.5)*native_raster.z;}
if (!(NATIVE_ALPHA_COMPARE(a,r))) discard;
#endif
