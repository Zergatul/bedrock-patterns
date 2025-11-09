inline long RotLeft64(long value, int distance)
{
    ulong x = value;
    return (x << distance) | (x >> (-distance & 63));
}

inline long MixStafford13(long value)
{
    ulong x = value;
    x = (x ^ (x >> 30)) * (ulong)0xBF58476D1CE4E5B9;
    x = (x ^ (x >> 27)) * (ulong)0x94D049BB133111EB;
    return x ^ (x >> 31);
}

inline long NextLong(__private long* lo, __private long* hi)
{
    long i = *lo;
    long j = *hi;
    long k = RotLeft64(i + j, 17) + i;
    j ^= i;
    *lo = RotLeft64(i, 49) ^ j ^ j << 21;
    *hi = RotLeft64(j, 28);
    return k;
}

inline long GetSeed(int x, int y, int z)
{
    long i = (long)(x * 3129871) ^ ((long)z * 116129781) ^ (long)y;
    i = i * i * 42317861 + i * 11;
    return i >> 16;
}

inline int IsBedrock(long lo, long hi, int x, int y, int z)
{
    long i = GetSeed(x, y, z);
    long j = i ^ lo;

    long lo2 = j;
    long hi2 = hi;

    long nextLong = RotLeft64(lo2 + hi2, 17) + lo2;
    long _24_bits = ((ulong)nextLong) >> (64 - 24);
    // float nextFloat = _24_bits * 5.9604645E-8F;
    // int condition = nextFloat < 0.20000000298023224F;
    int condition = _24_bits < 3355444;
    return condition;
}

inline int CheckBlock(long lo, long hi, int x, int y, int z, int status)
{
    long i = GetSeed(x, y, z);
    long j = i ^ lo;

    long lo2 = j;
    long hi2 = hi;

    long nextLong = RotLeft64(lo2 + hi2, 17) + lo2;
    long _24_bits = ((ulong)nextLong) >> (64 - 24);
    float nextFloat = _24_bits * 5.9604645E-8F;
    int condition = nextFloat < 0.20000000298023224F;

    return condition == status;
}

typedef struct {
    int x;
    int z;
} Coordinates;

#define X_MIN (-30000000)
#define X_MAX (+30000000)
#define Y_LEVEL (-60)

inline int CheckPattern(long seed, int z, Coordinates* hit)
{
    // UpgradeSeedTo128bitUnmixed(seed)
    long lo = seed ^ 7640891576956012809;
    long hi = lo + -7046029254386353131;
    // Mixed()
    lo = MixStafford13(lo);
    hi = MixStafford13(hi);
    // forkPositional()
    long v1 = NextLong(&lo, &hi);
    long v2 = NextLong(&lo, &hi);

    // fromHash("minecraft:bedrock_floor")
    lo = v1 ^ -4902288541591940475;
    hi = v2 ^ -4261393738273965164;

    // forkPositional
    v1 = NextLong(&lo, &hi);
    v2 = NextLong(&lo, &hi);
    lo = v1;
    hi = v2;

    for (int x = X_MIN; x <= X_MAX; x++)
    {
// !CHECKS!

        hit->x = x;
        hit->z = z;

        return 1;
    }

    return 0;
}

__kernel void Search
(
    long seed,
    int  z,
    __global long* out_seeds,
    __global int* out_coord_x,
    __global int* out_coord_z,
    __global int* out_count,
    int max_out
)
{
    size_t gid = get_global_id(0);

    Coordinates found;
    if (CheckPattern(seed, (z + gid), &found))
    {
        int idx = atomic_add(out_count, 1);
        if (idx < max_out)
        {
            out_seeds[idx] = seed;
            out_coord_x[idx] = found.x;
            out_coord_z[idx] = found.z;
        }
    }
}