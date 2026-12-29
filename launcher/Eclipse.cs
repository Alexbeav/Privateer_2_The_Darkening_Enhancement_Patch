using System;
using System.Windows.Media;
using System.Windows.Media.Imaging;

namespace P2Launcher
{
    // One static sky for the launcher's Play page. Drawn locally, without game data,
    // a rendering loop or a dependency on a particular GPU or installed mod.
    internal static class Eclipse
    {
        static readonly Lazy<BitmapSource> sky = new Lazy<BitmapSource>(Draw);
        public static BitmapSource Sky => sky.Value;

        static double Mix(double a, double b, double t) => a + (b - a) * t;
        static int Channel(double c) => (int)Math.Max(0, Math.Min(255, c));

        static BitmapSource Draw()
        {
            const int w = 1440, h = 500;
            const double cx = 1090, cy = 286, radius = 207, sx = 925, sy = 161;
            var pixels = new int[w * h];
            var random = new Random(1996);
            var noise = new double[256 * 256];
            for (int i = 0; i < noise.Length; i++)
                noise[i] = random.NextDouble();
            double Cloud(double x, double y)
            {
                int col = (int)Math.Floor(x), row = (int)Math.Floor(y);
                double u = x - col, v = y - row;
                int a = col & 255, b = (col + 1) & 255;
                int top = (row & 255) << 8, bottom = ((row + 1) & 255) << 8;
                return Mix(Mix(noise[top + a], noise[top + b], u),
                    Mix(noise[bottom + a], noise[bottom + b], u), v);
            }
            double Dust(double x, double y) => Cloud(x, y) * .45 + Cloud(2.1*x, 2.1*y) * .28 +
                Cloud(x*5, y*5) * .17 + Cloud(x*13, y*13) * .1;

            for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
            {
                double dx = x - cx, dy = y - cy, edge = Math.Sqrt(dx * dx + dy * dy) - radius;
                double u = x - sx, v = y - sy, sun = Math.Sqrt(u*u + v*v);
                double grain = random.NextDouble() - .5;
                double r, g, b;
                if (edge >= 0)
                {
                    double band = y + .33*(x-880);
                    double gas = Dust(x/147.0, band/62);
                    double dust = Dust(x/61.0, (band + 135*gas)/31);
                    double haze = Math.Max(0, gas + .65*dust - .53);
                    haze *= haze * Math.Exp(-Math.Pow((band - 248) / 193, 2));
                    double stars = random.NextDouble();
                    double light = stars > .995 ? 172 * Math.Pow((stars - .995) * 200, 3) : 0;
                    r = 5 + 49*haze + light;
                    g = 15 + 124*haze + light;
                    b = 27 + 159*haze + light;
                    double air = Math.Exp(-edge/22) + Math.Exp(-edge/3) + .4*Math.Exp(-edge/88);
                    double dawn = 1/(1+sun*sun/42000);
                    r += (18 + 112*dawn)*air;
                    g += (66 + 36*dawn)*air;
                    b += (88 - 20*dawn)*air;
                }
                else
                {
                    double rim = Math.Exp(edge/2.5) + .24*Math.Exp(edge/13);
                    double ice = Dust(x/69.0, y/63.0 + edge/111);
                    double day = Math.Max(0, (-dx*.8 - dy*.6)/radius);
                    double high = (day*day + .1)*Math.Exp(edge/28)*(.6 + 2.1*ice);
                    r = 4 + 30*rim + 19*high;
                    g = 10 + 87*rim + 44*high;
                    b = 18 + 140*rim + 62*high;
                }

                // Cold atmospheric rim and the much narrower, warm arc facing the sun.
                double arc = 1/(1 + sun*sun/18500);
                double gold = arc * (350*Math.Exp(-Math.Abs(edge)/2.8) + 108*Math.Exp(-Math.Abs(edge)/23));
                double glow = (edge >= 0 ? 1 : .56) * 250/(1 + sun*sun/6100);
                double core = 320/(1 + sun*sun/460) + 245*Math.Exp(-Math.Abs(v)/1.9 - Math.Abs(u)/144);
                r += gold + glow + 1.65*core;
                g += gold*.61 + glow*.50 + 1.11*core;
                b += gold*.20 + glow*.095 + .61*core;
                double strength = Math.Min(1, x/770.0);
                pixels[y*w+x] = (Channel(Mix(5,r,strength)+grain*3)<<16) |
                    (Channel(Mix(14,g,strength)+grain*3)<<8) | Channel(Mix(23,b,strength)+grain*3);
            }
            var image = BitmapSource.Create(w,h,96,96,PixelFormats.Bgr32,null,pixels,w*4);
            image.Freeze();
            return image;
        }
    }
}
