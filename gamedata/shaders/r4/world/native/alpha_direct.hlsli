#ifdef NATIVE_ALPHA_TEST
float a=o.a;float r=NATIVE_ALPHA_REFERENCE/255.0;
if (!(NATIVE_ALPHA_COMPARE(a,r))) discard;
#endif
