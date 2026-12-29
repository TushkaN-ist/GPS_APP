using System;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Security.Cryptography;
using System.Text;
using System.Threading;
using System.Threading.Tasks;

namespace Exporter
{
    internal static class DownloadTests
    {
        private sealed class Server : HttpMessageHandler
        {
            public Func<Uri, HttpResponseMessage> Respond;
            public bool Block;
            protected override Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken token) =>
                Block ? WaitForCancellation(token) : Task.FromResult(Respond(request.RequestUri));
            private static async Task<HttpResponseMessage> WaitForCancellation(CancellationToken token)
            {
                await Task.Delay(Timeout.Infinite, token).ConfigureAwait(false);
                throw new InvalidOperationException();
            }
        }

        private sealed class Progress : IProgress<DownloadProgress>
        {
            public Action<DownloadProgress> Observe;
            public void Report(DownloadProgress value) => Observe(value);
        }

        private static string Digest(byte[] bytes)
        {
            using (var md5 = MD5.Create()) return BitConverter.ToString(md5.ComputeHash(bytes)).Replace("-", "").ToLowerInvariant();
        }

        private static void Expect<T>(Action action) where T : Exception
        {
            try { action(); }
            catch (T) { return; }
            throw new Exception("Missing " + typeof(T).Name);
        }

        internal static void Run(string tempDirectory)
        {
            var source = new Uri("https://download.geofabrik.de/europe/monaco-latest.osm.pbf");
            string directory = Path.Combine(tempDirectory, "cache-" + Guid.NewGuid().ToString("N"));
            string path = Path.Combine(directory, "Монако.osm.pbf");
            byte[] first = Encoding.ASCII.GetBytes("\0\0\0\u000d\n\tOSMHeader\u0018\u0001A");
            byte[] second = (byte[])first.Clone();
            second[second.Length - 1]++;
            string expected = Digest(first);
            byte[] payload = first;
            long? length = null;
            int transfers = 0;
            string redirect = "/europe/monaco/monaco-261227.osm.pbf";
            var server = new Server();
            server.Respond = url =>
            {
                if (url.AbsoluteUri == source.AbsoluteUri + ".md5")
                    return new HttpResponseMessage { Content = new StringContent(expected + "  monaco-latest.osm.pbf\n") };
                if (url == source)
                    return new HttpResponseMessage(HttpStatusCode.TemporaryRedirect)
                        { Headers = { Location = new Uri(redirect, UriKind.RelativeOrAbsolute) } };
                if (url.Host != source.Host) throw new Exception("Untrusted redirect followed");
                transfers++;
                var body = new ByteArrayContent(payload);
                if (length.HasValue) body.Headers.ContentLength = length;
                return new HttpResponseMessage { Content = body };
            };
            var progress = new Progress();
            DownloadProgress last = null;
            progress.Observe = p => last = p;
            using (var downloader = new RegionDownload(server))
            try
            {
                void RunFetch(CancellationToken token = default) =>
                    downloader.FetchAsync(source, path, progress, token).GetAwaiter().GetResult();
                RunFetch();
                if (last.Checking || last.Received != first.Length || last.Total != first.Length) throw new Exception("Download progress");
                RunFetch();
                if (!last.Checking || transfers != 1) throw new Exception("Cache miss");
                expected = "invalid";
                Expect<InvalidDataException>(() => RunFetch());
                expected = Digest(second);
                Expect<InvalidDataException>(() => RunFetch());
                payload = second;
                length = second.Length + 1;
                Expect<InvalidDataException>(() => RunFetch());
                length = null;
                payload = Encoding.ASCII.GetBytes("<html>not an extract</html>");
                expected = Digest(payload);
                Expect<InvalidDataException>(() => RunFetch());
                payload = second;
                expected = Digest(second);
                redirect = "https://example.invalid/other.osm.pbf";
                Expect<InvalidDataException>(() => RunFetch());
                redirect = "/europe/monaco/monaco-261228.osm.pbf";
                using (var cancel = new CancellationTokenSource())
                {
                    progress.Observe = p => { if (!p.Checking) cancel.Cancel(); };
                    Expect<OperationCanceledException>(() => RunFetch(cancel.Token));
                }
                if (!File.ReadAllBytes(path).SequenceEqual(first) || Directory.GetFiles(directory).Length != 1)
                    throw new Exception("Failed transfer changed cache or leaked partial data");
                progress.Observe = p => last = p;
                RunFetch();
                if (!File.ReadAllBytes(path).SequenceEqual(second)) throw new Exception("Stale download");
            }
            finally
            {
                if (File.Exists(path)) File.Delete(path);
                if (Directory.Exists(directory)) Directory.Delete(directory);
            }
            Batch(tempDirectory, first);
        }

        private static void Batch(string tempDirectory, byte[] payload)
        {
            string cache = Path.Combine(tempDirectory, "batch-" + Guid.NewGuid().ToString("N"));
            string[] ids = { "moscow", "moscow_oblast" };
            string[] paths = ids.Select(id => Path.Combine(cache, id + ".osm.pbf")).ToArray();
            string digest = Digest(payload);
            bool offline = true;
            var server = new Server { Block = true };
            server.Respond = url =>
            {
                if (offline && url.AbsolutePath.Contains("moscow_oblast")) return new HttpResponseMessage(HttpStatusCode.ServiceUnavailable);
                if (url.AbsolutePath.EndsWith(".md5")) return new HttpResponseMessage { Content = new StringContent(digest) };
                return new HttpResponseMessage { Content = new ByteArrayContent(payload) };
            };
            using (var picker = new RegionPicker(cache))
            using (var client = new RegionDownload(server))
            try
            {
                var handle = picker.Handle;
                foreach (string id in ids)
                    picker.Rows.SetSelected(picker.Rows.Items.IndexOf(MapRegion.All.Single(r => r.Id == id)), true);
                var stalled = picker.DownloadAsync(client);
                picker.CancelOrClose();
                Tests.WaitForUi(stalled);
                if (picker.Busy || picker.Files.Length != 0 || picker.Chosen != 2) throw new Exception("Batch cancel");
                server.Block = false;
                Tests.WaitForUi(picker.DownloadAsync(client));
                if (picker.Files.Length != 0 || !File.Exists(paths[0]) || File.Exists(paths[1]))
                    throw new Exception("A partial batch must not be added");
                offline = false;
                Tests.WaitForUi(picker.DownloadAsync(client));
                if (!picker.Files.SequenceEqual(paths)) throw new Exception("Batch retry");
                using (var local = new RegionPicker(cache))
                {
                    foreach (string id in ids)
                        local.Rows.SetSelected(local.Rows.Items.IndexOf(MapRegion.All.Single(r => r.Id == id)), true);
                    local.UseSaved();
                    if (!local.Files.SequenceEqual(paths)) throw new Exception("Offline selection");
                }
            }
            finally
            {
                foreach (string path in paths) File.Delete(path);
                if (Directory.Exists(cache)) Directory.Delete(cache);
            }
        }
    }
}
