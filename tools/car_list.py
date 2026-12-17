"""The game's car list: which car model file and body style every drivable car uses, by the car's name.

FEData\\Data\\nfs5.car (front end car list): records of 1648 bytes from offset 177 + k*1648 - 0, each with the
physics file name (GameData\\Simulation\\CarData\\<sim>.sim) at the record's anchor, the car model file name
(GameData\\CarModel\\<model>.crp/.tpg) 50 bytes before it, the menu name 175 bytes before it and the body style index
(tpg [style<n+1>]) as the byte 271 bytes after it. The game keeps the .sim file's first field, the car's name
(e.g. '1991 965 T coupe 3.3L'), in the car (car+0x760 points to it): that is the runtime key.
Several cars can share a .sim (cop and civilian, the F versions of the factory cars); callers resolve those.
"""
import os, re
from paths import GAME

CAR_LIST = str(GAME / 'FEData/Data/nfs5.car')
SIM_DIR = str(GAME / 'GameData/Simulation/CarData')
RECORD, FIRST = 1648, 177


def _string(d, p):
    return d[p:d.index(b'\0', p)].decode('latin1')


def cars(car_list=CAR_LIST, sim_dir=SIM_DIR):
    """[dict(name, model, style, sim, menu)] for every car of the list (model in lower case, as the .crp files)"""
    d = open(car_list, 'rb').read(); out = []
    for o in range(FIRST, len(d) - 300, RECORD):
        sim = _string(d, o)
        if not re.fullmatch(r'[0-9A-Za-z]+', sim): continue
        path = os.path.join(sim_dir, sim + '.sim')
        if not os.path.exists(path): continue
        s = open(path, 'rb').read()
        out.append(dict(name=_string(s, 0), model=_string(d, o - 50).lower(), style=d[o + 271], sim=sim, menu=_string(d, o - 175)))
    return out


if __name__ == '__main__':
    for c in cars(): print('%-28s %-14s %2d %-16s %s' % (c['name'], c['model'], c['style'], c['sim'], c['menu']))
