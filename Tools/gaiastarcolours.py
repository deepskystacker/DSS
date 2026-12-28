#!/usr/bin/env python3
"""
Create the file of star colours that DeepSkyStacker uses for its Photometric Colour tab.

    python gaiastarcolours.py download <directory>      about 200 files, which takes a while
    python gaiastarcolours.py pack <directory> <file>   (GaiaStarColours.dat)

The download can be interrupted: run it again to get the files that are still missing.  The format of the
result is described in DeepSkyStackerKernel/PhotometricColour.h.

This uses data from the European Space Agency mission Gaia (https://www.cosmos.esa.int/gaia), processed by
the Gaia Data Processing and Analysis Consortium (DPAC).
"""
import array
import csv
import math
import os
import struct
import sys
import time
import urllib.error
import urllib.parse
import urllib.request
from concurrent.futures import ThreadPoolExecutor

SERVER = "https://gea.esac.esa.int/tap-server/tap/async"
TABLE = "gaiadr4.gaia_source"
CATALOGUE_EPOCH = 2017.5
EPOCH = 2027.0          # The positions in the file are for this year
FAINTEST = 13.0
PARALLEL = 4            # Jobs at the same time

# The archive never returns more rows than this, and doesn't say so if there are more
MAX_ROWS = 50000

# The top bits of source_id are a HEALPix position.  These are the 3072 pixels of level 4.
NR_PIXELS = 3072
PIXEL_SHIFT = 51
BRIGHT = f"phot_g_mean_mag < {FAINTEST} AND bp_rp IS NOT NULL"

MAGIC = b"DSSGAIA4"
CELLS_RA = 360
CELLS_DEC = 180


class NoRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, *args):
        return None


def request(url, data=None, attempts=6):
    """Returns the body, retrying if the server is busy"""
    for attempt in range(attempts):
        try:
            with urllib.request.urlopen(url, data, timeout=300) as response:
                return response.read()
        except (urllib.error.URLError, OSError):
            if attempt == attempts - 1:
                raise
            time.sleep(10 * (attempt + 1))


def start_job(query):
    data = urllib.parse.urlencode({"REQUEST": "doQuery", "LANG": "ADQL", "FORMAT": "csv", "PHASE": "RUN", "QUERY": query}).encode()
    opener = urllib.request.build_opener(NoRedirect)
    for attempt in range(6):
        try:
            opener.open(SERVER, data, timeout=120)
        except urllib.error.HTTPError as error:
            if error.code == 303:       # The normal answer: see the job
                return error.headers["Location"].replace("http://", "https://")
        except (urllib.error.URLError, OSError):
            pass
        time.sleep(10 * (attempt + 1))
    raise RuntimeError("The job can't be started")


def run_query(query):
    job = start_job(query)
    while True:
        phase = request(job + "/phase").decode().strip()
        if phase == "COMPLETED":
            return request(job + "/results/result")
        if phase in ("ERROR", "ABORTED"):
            raise RuntimeError(f"{phase}: {request(job + '/error').decode(errors='replace')[:500]}")
        time.sleep(5)


def star_counts(directory):
    """The number of stars in each pixel"""
    name = os.path.join(directory, "counts.csv")
    if not os.path.exists(name):
        print("Counting the stars", flush=True)
        body = run_query(f"SELECT source_id / {1 << PIXEL_SHIFT} AS pixel, COUNT(*) AS stars FROM {TABLE} "
                         f"WHERE {BRIGHT} GROUP BY pixel")
        with open(name, "wb") as file:
            file.write(body)
    counts = [0] * NR_PIXELS
    with open(name, newline="") as file:
        for row in csv.DictReader(file):
            counts[int(row["pixel"])] = int(row["stars"])
    return counts


def pieces(directory):
    """Ranges of pixels, each with as many stars as the archive will return: (first, end, stars)"""
    result = []
    first = 0
    total = 0
    for pixel, stars in enumerate(star_counts(directory)):
        if stars > MAX_ROWS:
            raise RuntimeError("There are too many stars in a pixel: use a higher level")
        if total + stars > MAX_ROWS:
            result.append((first, pixel, total))
            first = pixel
            total = 0
        total += stars
    result.append((first, NR_PIXELS, total))
    return result


def piece_name(directory, piece):
    return os.path.join(directory, f"pixels{piece[0]:04}-{piece[1]:04}.csv")


def download_piece(directory, piece):
    name = piece_name(directory, piece)
    if os.path.exists(name):
        return
    first, end, expected = piece
    started = time.time()
    body = run_query(f"SELECT ra, dec, pmra, pmdec, phot_g_mean_mag, bp_rp FROM {TABLE} WHERE {BRIGHT} "
                     f"AND source_id >= {first << PIXEL_SHIFT} AND source_id < {end << PIXEL_SHIFT}")
    rows = body.count(b"\n") - 1
    if not body.startswith(b"ra,dec,") or rows != expected:
        raise RuntimeError(f"there are {rows} rows instead of {expected}")
    with open(name + ".part", "wb") as file:
        file.write(body)
    os.replace(name + ".part", name)
    print(f"{os.path.basename(name)}: {rows} stars, {time.time() - started:.0f} s", flush=True)


def download(directory):
    os.makedirs(directory, exist_ok=True)
    todo = pieces(directory)
    print(f"{sum(piece[2] for piece in todo)} stars in {len(todo)} pieces", flush=True)
    failed = []

    def attempt(piece):
        try:
            download_piece(directory, piece)
        except Exception as error:      # Continue with the others
            failed.append(piece)
            print(f"Pixels {piece[0]} to {piece[1]} failed: {error}", flush=True)

    with ThreadPoolExecutor(PARALLEL) as pool:
        list(pool.map(attempt, todo))
    if failed:
        sys.exit(f"{len(failed)} pieces failed.  Run this again to retry.")


def pack(directory, name):
    cells = [array.array("H") for _ in range(CELLS_RA * CELLS_DEC)]
    years = EPOCH - CATALOGUE_EPOCH
    count = 0
    for piece in pieces(directory):
        with open(piece_name(directory, piece), newline="") as file:
            reader = csv.reader(file)
            next(reader)
            for ra, dec, pm_ra, pm_dec, magnitude, colour in reader:
                ra = float(ra)
                dec = float(dec)
                if pm_ra and pm_dec:
                    # In milliarcseconds per year.  That in RA is multiplied by cos(dec) in the catalogue.
                    ra += float(pm_ra) * years / 3.6e6 / max(math.cos(math.radians(dec)), 1e-6)
                    dec = min(90.0, max(-90.0, dec + float(pm_dec) * years / 3.6e6))
                ra %= 360.0
                dec += 90.0
                cell_ra = min(int(ra), CELLS_RA - 1)
                cell_dec = min(int(dec), CELLS_DEC - 1)
                cells[cell_dec * CELLS_RA + cell_ra].extend((
                    min(65535, round((ra - cell_ra) * 65536)),
                    min(65535, round((dec - cell_dec) * 65536)),
                    min(65535, max(0, round(float(magnitude) * 1000))),
                    min(32767, max(-32768, round(float(colour) * 1000))) & 0xFFFF))
                count += 1

    first = [0]
    for cell in cells:
        first.append(first[-1] + len(cell) // 4)
    with open(name, "wb") as file:
        file.write(MAGIC)
        file.write(struct.pack(f"<{len(first)}I", *first))
        for cell in cells:
            if sys.byteorder == "big":
                cell.byteswap()
            file.write(cell.tobytes())
    print(f"{count} stars, {os.path.getsize(name)} bytes")


if len(sys.argv) == 3 and sys.argv[1] == "download":
    download(sys.argv[2])
elif len(sys.argv) == 4 and sys.argv[1] == "pack":
    pack(sys.argv[2], sys.argv[3])
else:
    sys.exit(__doc__)
