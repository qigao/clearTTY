#ifndef CLEARTTY_COLR_SHADER_H
#define CLEARTTY_COLR_SHADER_H
/* All opcodes/indices/modes are admitted by the immutable constructor tape. */
#define GTY_COLR_SHADER \
"layout(std430,binding=2) readonly buffer P{uvec4 paints[];};" \
"float lum(vec3 c){return dot(c,vec3(.3,.59,.11));}" \
"float sat(vec3 c){return max(c.r,max(c.g,c.b))-min(c.r,min(c.g,c.b));}" \
"vec3 setlum(vec3 c,float l){c+=l-lum(c);float n=min(c.r,min(c.g,c.b)),x=max(c.r,max(c.g,c.b));" \
"if(n<0.)c=l+(c-l)*l/(l-n);if(x>1.)c=l+(c-l)*(1.-l)/(x-l);return c;}" \
"vec3 setsat(vec3 c,float s){int lo=0,mi=1,hi=2,tmp;" \
"if(c[lo]>c[mi]){tmp=lo;lo=mi;mi=tmp;}if(c[mi]>c[hi]){tmp=mi;mi=hi;hi=tmp;}" \
"if(c[lo]>c[mi]){tmp=lo;lo=mi;mi=tmp;}" \
"if(c[hi]>c[lo]){c[mi]=(c[mi]-c[lo])*s/(c[hi]-c[lo]);c[hi]=s;}else{c[mi]=0.;c[hi]=0.;}c[lo]=0.;return c;}" \
"float sep(uint m,float s,float b){float r;" \
"if(m==13u)r=b+s-b*s;if(m==14u)r=b<=.5?2.*b*s:1.-2.*(1.-b)*(1.-s);" \
"if(m==15u)r=min(b,s);if(m==16u)r=max(b,s);" \
"if(m==17u)r=b==0.?0.:s==1.?1.:min(1.,b/(1.-s));" \
"if(m==18u)r=b==1.?1.:s==0.?0.:1.-min(1.,(1.-b)/s);" \
"if(m==19u)r=s<=.5?2.*b*s:1.-2.*(1.-b)*(1.-s);" \
"if(m==20u){float d=b<=.25?((16.*b-12.)*b+4.)*b:sqrt(b);r=s<=.5?b-(1.-2.*s)*b*(1.-b):b+(2.*s-1.)*(d-b);}" \
"if(m==21u)r=abs(b-s);if(m==22u)r=b+s-2.*b*s;if(m==23u)r=b*s;return r;}" \
"vec4 composite(uint m,vec4 s,vec4 b){" \
"if(m==12u)return min(vec4(1.),s+b);" \
"if(m>12u){vec3 cs=s.a==0.?vec3(0.):s.rgb/s.a,cb=b.a==0.?vec3(0.):b.rgb/b.a,v;" \
"if(m<24u)v=vec3(sep(m,cs.r,cb.r),sep(m,cs.g,cb.g),sep(m,cs.b,cb.b));" \
"if(m==24u)v=setlum(setsat(cs,sat(cb)),lum(cb));if(m==25u)v=setlum(setsat(cb,sat(cs)),lum(cb));" \
"if(m==26u)v=setlum(cs,lum(cb));if(m==27u)v=setlum(cb,lum(cs));" \
"return vec4(s.rgb*(1.-b.a)+b.rgb*(1.-s.a)+s.a*b.a*v,s.a+b.a*(1.-s.a));}" \
"float f[6]=float[6](0.,1.,s.a,b.a,1.-s.a,1.-b.a);" \
"uvec2 q[12]=uvec2[12](uvec2(0,0),uvec2(1,0),uvec2(0,1),uvec2(1,4),uvec2(5,1),uvec2(3,0)," \
"uvec2(0,2),uvec2(5,0),uvec2(0,4),uvec2(3,4),uvec2(5,2),uvec2(5,4));" \
"return s*f[q[m].x]+b*f[q[m].y];}" \
"vec4 plane(uint p){return sample_atlas(uv+vec2(0.,float(p)*layer_stride));}" \
"vec4 paintgraph(){uint base=foreground_layers,count=paints[base].y;vec4 values[64];" \
"for(uint i=0u;i<count;++i){uvec4 op=paints[base+1u+i];" \
"if(op.x==1u){vec4 base_color=op.y==0xffffffffu?vec4(0.):plane(op.y);" \
"if(op.z!=0xffffffffu){float a=plane(op.z).a;base_color=vec4(color.rgb*a,a)+base_color*(1.-a);}values[i]=base_color;}" \
"else if(op.x==4u){vec4 fixed_color=plane(op.y);float weight=op.z==0xffffffffu?0.:plane(op.z).a;" \
"vec3 basis=fixed_color.a==0.?vec3(0.):fixed_color.rgb/fixed_color.a;" \
"vec3 s=mix(basis,layer_ink,weight);" \
"vec3 rgb=mix(s/12.92,pow((s+.055)/1.055,vec3(2.4)),step(vec3(.04045),s));" \
"values[i]=vec4(rgb*fixed_color.a,fixed_color.a);}" \
"else if(op.x==2u)values[i]=values[op.y]*plane(op.z).a;" \
"else if(op.x==5u){vec4 m=values[op.z];float k=m.a;" \
"if(op.w==1u){vec3 c=m.a==0.?vec3(0.):m.rgb/m.a;" \
"c=mix(12.92*c,1.055*pow(c,vec3(1./2.4))-.055,step(vec3(.0031308),c));k=dot(c,vec3(.2125,.7154,.0721))*m.a;}values[i]=values[op.y]*k;}" \
"else if(op.x==6u){vec4 s=values[op.y],b=values[op.z];vec3 sc=s.a==0.?vec3(0.):s.rgb/s.a,bc=b.a==0.?vec3(0.):b.rgb/b.a;" \
"sc=mix(12.92*sc,1.055*pow(sc,vec3(1./2.4))-.055,step(vec3(.0031308),sc));" \
"bc=mix(12.92*bc,1.055*pow(bc,vec3(1./2.4))-.055,step(vec3(.0031308),bc));" \
"float a=s.a+b.a*(1.-s.a);vec3 c=a==0.?vec3(0.):(sc*s.a+bc*b.a*(1.-s.a))/a;" \
"c=mix(c/12.92,pow((c+.055)/1.055,vec3(2.4)),step(vec3(.04045),c));values[i]=vec4(c*a,a);}" \
"else values[i]=composite(op.w,values[op.y],values[op.z]);}return values[count-1u]*color.a;}"
#endif
