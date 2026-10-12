// Tarnished stat allocation: growth rule against the generator's golden vectors, plus the point budget rules.
#include "hero_stats_data.h"
void RunHeroStatsTests(){
    using namespace chr::world::stats;
    for(int v=0;v<kHeroStatVectorCount;++v){
        int rows[kCheckpoints][kAttributes]{};ComputeRows(kHeroStatVectors[v],kWylderStats,rows);
        for(int c=0;c<kCheckpoints;++c)for(int s=0;s<kAttributes;++s)Check(rows[c][s]==kHeroStatVectorRows[v][c][s]);
        for(int s=0;s<kAttributes;++s){Check(rows[kCheckpoints-1][s]==kHeroStatVectors[v][s]);for(int c=1;c<kCheckpoints;++c)Check(rows[c][s]>=rows[c-1][s]);for(int c=0;c<kCheckpoints;++c)Check(rows[c][s]>=1);}
    }
    // Defaults reproduce the shipped rows' attribute bytes (offsets 6..13).
    {int rows[kCheckpoints][kAttributes]{};int defaults[kAttributes];for(int& d:defaults)d=kDefaultValue;ComputeRows(defaults,kWylderStats,rows);
     for(int c=0;c<kCheckpoints;++c)for(int s=0;s<kAttributes;++s)Check(kHeroDefaultRows[c][6+s]==rows[c][s]);
     Check(PointsLeft(defaults)==0);}
    int values[kAttributes];for(int& v:values)v=kDefaultValue;
    Check(ApplyRequest(values,7,0));for(int v:values)Check(v==kMinimum);Check(PointsLeft(values)==128);
    Check(ApplyRequest(values,3,0));Check(values[0]==20&&PointsLeft(values)==118);                // +10
    for(int i=0;i<20;++i)ApplyRequest(values,3,1);Check(values[1]<=kMaximum&&PointsLeft(values)>=0); // cannot exceed the cap or the budget
    ApplyRequest(values,7,0);for(int s=0;s<kAttributes;++s)ApplyRequest(values,3,s);               // +10 each: 80 points spent
    for(int i=0;i<12;++i)ApplyRequest(values,3,2);Check(PointsLeft(values)==0&&values[2]<=kMaximum);// spends only what is left
    const int before=values[3];Check(ApplyRequest(values,1,3));Check(values[3]==before);          // nothing left to add
    Check(ApplyRequest(values,5,3)&&values[3]==before-5);                                           // refunding a few points works
    ApplyRequest(values,7,0);Check(ApplyRequest(values,6,4)&&values[4]==kMinimum);                  // never below the minimum
    Check(!ApplyRequest(values,0,0)&&!ApplyRequest(values,9,0)&&!ApplyRequest(values,1,8)&&!ApplyRequest(values,1,-1));
    Check(ApplyRequest(values,8,0));for(int v:values)Check(v==kDefaultValue);
    printf("Hero stats checks: %u\n",checks-0);
}
