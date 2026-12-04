#include "ui.vs"
Varying VSColor(InputColor i) {Input v;v.p=i.p;v.color=i.color;v.uv=0;return VS(v);}
