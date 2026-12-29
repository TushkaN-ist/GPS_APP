using System;
using System.Diagnostics;
using System.IO;
using System.Net;
using System.Net.Http;
using System.Security.Authentication;
using System.Security.Cryptography;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading;
using System.Threading.Tasks;
using static Exporter.Languages;

namespace Exporter
{
    internal sealed class DownloadProgress
    {
        public long Received, Total;
        public bool Checking;
    }

    internal sealed class RegionDownload : IDisposable
    {
        private readonly HttpClient client;
        private const int IdleMs = 60000;
        private const int Block = 128 * 1024;

        internal RegionDownload() : this(new HttpClientHandler
        {
            AllowAutoRedirect = false,
            UseCookies = false,
            // A standalone csc build may inherit the .NET 4.0 SSL3/TLS1.0 defaults.
            SslProtocols = ServicePointManager.SecurityProtocol == SecurityProtocolType.SystemDefault
                ? SslProtocols.None : SslProtocols.Tls12
        }) { }

        internal RegionDownload(HttpMessageHandler handler)
        {
            client = new HttpClient(handler) { Timeout = Timeout.InfiniteTimeSpan };
            client.DefaultRequestHeaders.UserAgent.ParseAdd("GPS-Vector-MapExporter/0.21");
        }

        public void Dispose() => client.Dispose();

        private static bool Allowed(Uri uri, string extension) =>
            uri != null && uri.IsAbsoluteUri && uri.Scheme == Uri.UriSchemeHttps && uri.IsDefaultPort &&
            uri.UserInfo == "" && uri.Query == "" && uri.Fragment == "" &&
            (uri.Host == "download.geofabrik.de" ||
             uri.Host == "download.openstreetmap.fr" && uri.AbsolutePath.StartsWith("/extracts/", StringComparison.Ordinal)) &&
            uri.AbsolutePath.EndsWith(extension, StringComparison.Ordinal);

        // Geofabrik redirects the latest snapshot to a dated file on the same host.
        private async Task<HttpResponseMessage> Get(Uri url, string extension, CancellationTokenSource idle)
        {
            for (int hop = 0; hop < 5; hop++)
            {
                if (!Allowed(url, extension)) break;
                idle.CancelAfter(IdleMs);
                var response = await client.GetAsync(url, HttpCompletionOption.ResponseHeadersRead, idle.Token).ConfigureAwait(false);
                if (response.StatusCode == HttpStatusCode.OK && response.Content != null) return response;
                using (response)
                {
                    if ((int)response.StatusCode < 300 || (int)response.StatusCode >= 400)
                    {
                        response.EnsureSuccessStatusCode();
                        break;
                    }
                    var location = response.Headers.Location;
                    if (location == null || !Uri.TryCreate(url, location, out Uri next) || next.Host != url.Host) break;
                    url = next;
                }
            }
            throw new InvalidDataException(T("DL_INVALID"));
        }

        private async Task<string> Checksum(Uri source, CancellationTokenSource idle)
        {
            using (var response = await Get(new Uri(source.AbsoluteUri + ".md5"), ".osm.pbf.md5", idle).ConfigureAwait(false))
            using (idle.Token.Register(response.Dispose))
            using (var stream = await response.Content.ReadAsStreamAsync().ConfigureAwait(false))
            {
                var buffer = new byte[1024];
                int length = 0;
                while (length < buffer.Length)
                {
                    int n = await stream.ReadAsync(buffer, length, buffer.Length - length, idle.Token).ConfigureAwait(false);
                    if (n == 0) break;
                    length += n;
                }
                string text = Encoding.ASCII.GetString(buffer, 0, length).Trim();
                if (length == buffer.Length || !Regex.IsMatch(text, @"^[A-Fa-f0-9]{32}([ \t]+\*?[^\r\n]+)?$"))
                    throw new InvalidDataException(T("DL_CHECKSUM"));
                return text.Substring(0, 32);
            }
        }

        // Hash cached files and newly received bytes identically. The checksum is the
        // provider's transfer-integrity check. Both resources must be fetched over HTTPS.
        private static async Task<bool> Verify(Stream input, Stream output, long total, string expected,
                                               IProgress<DownloadProgress> progress, CancellationTokenSource idle)
        {
            bool checking = output == null;
            var timer = Stopwatch.StartNew();
            long received = 0;
            var buffer = new byte[Block];
            var prefix = new byte[15];
            void Report() => progress?.Report(new DownloadProgress { Checking = checking, Total = total, Received = received });
            Report();
            using (var md5 = MD5.Create())
            {
                while (true)
                {
                    if (!checking) idle.CancelAfter(IdleMs);
                    int n = await input.ReadAsync(buffer, 0, buffer.Length, idle.Token).ConfigureAwait(false);
                    if (n == 0) break;
                    if (received < prefix.Length)
                    {
                        int offset = (int)received;
                        Buffer.BlockCopy(buffer, 0, prefix, offset, Math.Min(n, prefix.Length - offset));
                        if (offset + n >= prefix.Length && (prefix[0] != 0 || prefix[1] != 0 ||
                            Encoding.ASCII.GetString(prefix, 4, 11) != "\n\tOSMHeader")) return false;
                    }
                    received += n;
                    if (total > 0 && received > total) return false;
                    md5.TransformBlock(buffer, 0, n, null, 0);
                    if (!checking) await output.WriteAsync(buffer, 0, n, idle.Token).ConfigureAwait(false);
                    if (timer.ElapsedMilliseconds >= 100) { Report(); timer.Restart(); }
                }
                int headerSize = (prefix[2] << 8) | prefix[3];
                if (headerSize < 13 || received <= 4 + headerSize || total > 0 && received != total) return false;
                md5.TransformFinalBlock(Array.Empty<byte>(), 0, 0);
                Report();
                return string.Equals(BitConverter.ToString(md5.Hash).Replace("-", ""), expected, StringComparison.OrdinalIgnoreCase);
            }
        }

        internal async Task<string> FetchAsync(Uri source, string destination, IProgress<DownloadProgress> progress, CancellationToken token)
        {
            token.ThrowIfCancellationRequested();
            if (!Allowed(source, ".osm.pbf")) throw new InvalidDataException(T("DL_INVALID"));
            string temp = destination + "." + Guid.NewGuid().ToString("N") + ".part";
            using (var idle = CancellationTokenSource.CreateLinkedTokenSource(token))
            try
            {
                string expected = await Checksum(source, idle).ConfigureAwait(false);
                idle.CancelAfter(Timeout.Infinite);
                if (File.Exists(destination))
                {
                    using (var old = new FileStream(destination, FileMode.Open, FileAccess.Read, FileShare.Read, Block, true))
                        if (await Verify(old, null, old.Length, expected, progress, idle).ConfigureAwait(false))
                        {
                            idle.Token.ThrowIfCancellationRequested();
                            return destination;
                        }
                }

                Directory.CreateDirectory(Path.GetDirectoryName(destination));
                using (var response = await Get(source, ".osm.pbf", idle).ConfigureAwait(false))
                // Framework network streams may ignore cancellation while blocked in ReadAsync.
                using (idle.Token.Register(response.Dispose))
                {
                    if (response.Content.Headers.ContentLength == 0) throw new InvalidDataException(T("DL_INVALID"));
                    long total = response.Content.Headers.ContentLength ?? 0;
                    var drive = Path.GetPathRoot(destination);
                    if (total > 0 && drive.Length == 3 && new DriveInfo(drive).AvailableFreeSpace < total)
                        throw new IOException(T("DL_SPACE"));
                    using (var stream = await response.Content.ReadAsStreamAsync().ConfigureAwait(false))
                    using (var file = new FileStream(temp, FileMode.CreateNew, FileAccess.Write, FileShare.None, Block, true))
                        if (!await Verify(stream, file, total, expected, progress, idle).ConfigureAwait(false))
                            throw new InvalidDataException(T("DL_CHECKSUM"));
                }
                idle.Token.ThrowIfCancellationRequested();
                if (File.Exists(destination)) File.Replace(temp, destination, null);
                else File.Move(temp, destination);
                return destination;
            }
            catch (Exception) when (idle.IsCancellationRequested)
            {
                token.ThrowIfCancellationRequested();
                throw new TimeoutException(T("DL_TIMEOUT"));
            }
            finally
            {
                if (File.Exists(temp)) File.Delete(temp);
            }
        }
    }
}
