#include "native_material_kl2.hpp"
#include <cstdio>
#include <cstdlib>
#include <limits>

using namespace NativeMaterialKL2;
unsigned checks=0;
void Check(bool value,const char* why){
    ++checks;
    if(!value){std::fprintf(stderr,"%s\n",why);std::exit(1);}
}
int main(){
    for(unsigned m=0;m<16;++m)Check(Select(m)==(m<4||m==7?m:0),"mode mask");
    float source[18]{},out[18]{};
    for(unsigned i=0;i<16;++i)source[i+1]=float(i)-7.5f;
    source[1]=-0.f;
    Check(Pack(source+1,out+1,16),"unaligned matrix");
    for(unsigned i=0;i<16;++i){
        const unsigned expected=1+i/4+(i%4)*4;
        Check(!std::memcmp(out+i+1,source+expected,4),"matrix row order");
    }
    Check(Pack(source+1,out+1,4)&&!std::memcmp(source+1,out+1,16),"vector order");
    for(unsigned i=0;i<16;++i){
        float before[18];std::memcpy(before,out,sizeof(out));
        source[i+1]=std::numeric_limits<float>::quiet_NaN();
        Check(!Pack(source+1,out+1,16)&&!std::memcmp(before,out,sizeof(out)),"nonfinite matrix fallback");
        source[i+1]=float(i+1);
    }
    Check(!Pack(source+1,out+1,12),"unsupported matrix");
    available=Arrays|Batch;
    requested=3;
    {
        RenderReadKL2::Consumer queue(true);
        Scope scope(true);
        Check(Enabled(Arrays)&&Enabled(Batch),"live queue");
        {RenderReadKL2::Consumer nested(true);Scope other(true);
            Check(!Enabled(Arrays)&&!Enabled(Batch),"nested queue bypass");}
        Check(Enabled(Batch),"nested queue return");
        ++work.counts.arrays;
    }
    Check(!Enabled(Arrays)&&Snapshot().arrays==1,"no work outside queue");
    {
        RenderReadKL2::Consumer queue(true);Scope scope(false);
        Check(!Enabled(Batch),"missing ticket");
    }
    available=Arrays;
    {RenderReadKL2::Consumer queue(true);Scope scope(true);
        Check(!Enabled(Arrays),"partial hook installation");}
    available=Arrays|Batch;
    {RenderReadKL2::Consumer queue(true);Scope scope(true);
        work.Invalidate();Check(!Enabled(Batch),"stop after mismatch");}
    {RenderReadKL2::Consumer queue(true);Scope scope(true);
        Check(!Enabled(Batch)&&Snapshot().errors==1,"fault survives queue");}
#if defined(__i386__) || defined(_M_IX86)
    // Fake effect with the two independent vertex bindings used by the
    // rigid pass. Every invalid descriptor must keep the native commit.
    alignas(16) Word fx[96]{},wrapper[4]{},manager[2]{},list[2]{0,1};
    Word deps[2]{},dirty=0x101,stamp=99,last=98,states[54]{},record[2][6]{},desc[2][24]{};
    Word links[2][2]{},item[2][4]{};
    alignas(16) float values[28]{},staged[28]{},rows[28]{};
    auto ptr=[](auto* p){return reinterpret_cast<Ptr>(p);};
    library=0x10000000;game=0x400000;
    fx[0]=library+0xcc88;fx[3]=ptr(wrapper);wrapper[0]=library+0xf230;
    wrapper[3]=ptr(manager);manager[0]=game+0x76713c;manager[1]=0x10000;
    fx[0x5c/4]=4;fx[0x130/4]=2;fx[0x138/4]=0x40;fx[0xd0/4]=2;
    fx[0x12c/4]=ptr(list);fx[0xdc/4]=ptr(deps);fx[0x128/4]=ptr(&dirty);fx[0x4c/4]=ptr(states);
    fx[0x64/4]=ptr(&last);fx[0x3c/4]=ptr(&stamp);
    for(unsigned k=0;k<2;++k){
        unsigned n=k?3:4;
        deps[k]=ptr(links[k]);links[k][0]=ptr(item[k]);
        item[k][0]=ptr(record[k]);item[k][3]=k;states[k*27+3]=1;
        record[k][0]=ptr(staged+16*k);record[k][1]=ptr(&stamp);
        record[k][2]=0xc000000;record[k][3]=ptr(desc[k]);record[k][4]=0x1700000|n;
        record[k][5]=k*4;desc[k][6]=k;desc[k][20]=n*65536+k*4;
        desc[k][22]=ptr(values+16*k);desc[k][23]=n*16;
    }
    for(unsigned i=0;i<28;++i)values[i]=float(i*3)+.25f;
    Plan plan{};
    auto valid=[&]{return PlanGroup(ptr(fx),plan);};
    Check(valid()&&plan.width==3,"two independent bindings");
    Gather(plan,rows);Check(!std::memcmp(values,rows,sizeof(rows)),"gather 4+3");
    auto rejects=[&](Word& field,Word v,const char* reason){
        const auto saved=field;field=v;Check(!valid(),reason);field=saved;
    };
    rejects(fx[0],0,"foreign effect");rejects(wrapper[0],0,"other wrapper");
    rejects(manager[0],0,"foreign state manager");rejects(fx[0x130/4],3,"more dirty items");
    rejects(stamp,last,"old epoch");rejects(list[1],2,"index outside effect");
    rejects(links[1][1],1,"shared binding");rejects(states[3],0,"inactive state");
    rejects(record[0][2],0xd000000,"pixel parameter");rejects(record[1][5],5,"register gap");
    rejects(record[1][4],0x1720003,"already processed");rejects(record[1][1],0,"no version");
    rejects(desc[1][23],64,"invalid byte length");rejects(desc[1][6],0,"parameter alias");
    rejects(desc[1][20],4,"descriptor width");rejects(record[1][0],ptr(staged),"aliased scratch");
    record[1][4]=0x1710001;desc[1][20]=65540;desc[1][23]=16;
    Check(valid()&&plan.width==1,"two independent bindings 4+1");
    rows[20]=-5;Gather(plan,rows);
    Check(!std::memcmp(values,rows,80)&&rows[20]==-5,"only active bytes");
    for(unsigned n:{2u,3u}){
        alignas(16) Word params[3]{0,1,2},heads[3]{},linksByIndex[3][3]{},activeStates[4*27]{};
        Word nodes[4][4]{},binding[4][6]{},description[4][24]{};
        alignas(16) float input[4][16]{},scratch[4][16]{},block[36]{};
        fx[0x130/4]=fx[0xd0/4]=n;fx[0x12c/4]=ptr(params);fx[0xdc/4]=ptr(heads);
        fx[0x4c/4]=ptr(activeStates);dirty=0x010101;
        for(unsigned i=0;i<=n;++i){
            const auto index=i==n?n-1:i;
            const unsigned width=i==0?4:(n==3&&i==1?3:1);
            const unsigned first=i==n?(n==3?3:0):(i==n-1?4:0);
            heads[index]=ptr(linksByIndex[index]);
            linksByIndex[index][i==n?1:0]=ptr(nodes[i]);nodes[i][0]=ptr(binding[i]);
            nodes[i][3]=i;activeStates[i*27+3]=1;
            binding[i][0]=ptr(scratch[i]);binding[i][1]=ptr(&stamp);
            binding[i][2]=(i==n||(i==1&&n==3))?0xd000000:0xc000000;
            binding[i][3]=ptr(description[i]);binding[i][4]=0x1700000|width;binding[i][5]=first;
            description[i][6]=index;description[i][20]=(width<<16)|first;
            description[i][22]=ptr(input[i]);description[i][23]=width*16;
        }
        JointPlan jp;
        auto ok=[&](){return JointLayout(ptr(fx),jp);};
        Check(ok()&&jp.pixelRows==(n==3?4:1),"joint VS and PS layout");
        for(unsigned i=0;i<=n;++i){
            const auto pixel=binding[i][2]==0xd000000;
            Check(JointBytes(i,n)==description[i][23]&&
                JointRows(block,i,n)==block+(pixel?20:0)+binding[i][5]*4,"register order");
        }
        auto deny=[&](Word& dst,Word changed){Word old=dst;dst=changed;Check(!ok(),"reject changed joint plan");dst=old;};
        deny(linksByIndex[n-1][2],ptr(nodes[0]));deny(linksByIndex[n-1][1],0);
        deny(linksByIndex[0][1],ptr(nodes[1]));deny(activeStates[3],0);deny(dirty,1);
        deny(params[n-1],n);deny(fx[0x138/4],0x44);deny(last,stamp);
        deny(binding[n][5],5);deny(binding[n][2],0xc000000);deny(binding[n][4],0x1720001);
        deny(binding[n][0],ptr(scratch[0])+12);deny(description[n][22],ptr(scratch[0]));
        deny(description[n][23],64);deny(description[n][6],0);
        deny(binding[n][1],0);deny(binding[n][3],ptr(description[0]));
    }
    {
        Word param[26]{},heads[26]{},linksByParam[26][3]{},activeStates[26*27]{};
        Word nodes[30][4]{},binding[30][6]{},description[26][24]{};
        unsigned char touched[26];std::memset(touched,1,sizeof touched);
        alignas(16) float input[26][16]{},scratch[26][16]{};
        fx[0x130/4]=fx[0xd0/4]=26;fx[0x12c/4]=ptr(param);fx[0xdc/4]=ptr(heads);
        fx[0x4c/4]=ptr(activeStates);fx[0x128/4]=ptr(touched);
        constexpr unsigned registers[]={0,4,8,12,16,20,24,28,32,36,40,44,48,52,57,58,59,60,53,54,55,56,62,63,64,65};
        for(unsigned i=0;i<26;++i){
            const unsigned width=i<13?4:1;
            param[i]=i;heads[i]=ptr(linksByParam[i]);linksByParam[i][0]=ptr(nodes[i]);
            nodes[i][0]=ptr(binding[i]);nodes[i][3]=i;activeStates[i*27+3]=1;
            binding[i][0]=ptr(scratch[i]);binding[i][1]=ptr(&stamp);binding[i][2]=0xc000000;
            binding[i][3]=ptr(description[i]);binding[i][4]=i==25?0x1710001:0x1700000|width;
            binding[i][5]=registers[i];
            description[i][6]=i;description[i][20]=(width<<16)|registers[i];
            description[i][22]=ptr(input[i]);description[i][23]=width*16;
            for(unsigned j=0;j<width*4;++j)input[i][j]=float(4*registers[i]+j);
            if(i>=22){
                linksByParam[i][1]=ptr(nodes[i+4]);nodes[i+4][0]=ptr(binding[i+4]);
                binding[i+4][2]=0x11000000;binding[i+4][4]=0x1910000;
            }
        }
        MatrixPlan mp;
        auto match=[&](){return MatrixLayout(ptr(fx),mp);};
        Check(match(),"matrix register range");
        for(unsigned j=0;j<61*4;++j)Check(mp.rows[j]==float(j),"exact matrix row");
        auto reject=[&](Word& dst,Word change){const auto orig=dst;dst=change;Check(!match(),"invalid VS layout");dst=orig;};
        reject(fx[0x130/4],25);reject(fx[0x138/4],0x41);reject(binding[22][5],61);
        reject(linksByParam[22][1],0);reject(binding[29][2],0xd000000);
        reject(binding[14][5],61);reject(binding[15][2],0xd000000);reject(binding[15][4],0x1720001);
        reject(linksByParam[8][1],ptr(nodes[0]));reject(description[2][22],ptr(scratch[0]));
        reject(param[1],0);reject(description[1][23],16);reject(activeStates[3],0);
        reject(description[2][6],26);reject(binding[17][1],0);reject(stamp,last);
        touched[2]=0;Check(!match(),"matrix must be dirty");
    }
#endif
    std::printf("KL2 materials: %u checks passed.\n",checks);
}
