import sys,csv; sys.path.insert(0,sys.argv[1]); out=sys.argv[2]
from g5.anomaly import AnomalyConfig, coord_valid
from pyproj import Proj
for n,lon,lat in (('Shenzhen',114.06,22.54),('Wuhan',114.30,30.59),('Singapore',103.85,1.33)):
    f=Proj('EPSG:32650').get_factors(lon,lat); print(n,'default bbox accepts:',coord_valid(lon,lat),'| UTM50N scale %.4f, convergence %.2f deg'%(f.meridional_scale,f.meridian_convergence))
from hmm.observation import point_sigma; from hmm.types import HMMConfig
print('sigma used for accuracy=15:',point_sigma({'accuracy':15.0},HMMConfig()),'| for accuracy_m=15:',point_sigma({'accuracy_m':15.0},HMMConfig()))
