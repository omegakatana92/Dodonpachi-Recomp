#include "../../frontend/fe.h"
extern const FeAdapter *fe_adapter_entry(void);
int main(int argc,char **argv){ return fe_main(argc,argv,fe_adapter_entry()); }
