namespace Maps;

internal sealed partial record Export
{
    private void PackResult(string source,string key)
    {
        int previous=-1;
        GpsMap.Pack(source,Path.Combine("packed",key+".gpsmap"),VolumeMiB,(done,total) =>
        {
            int percent=(int)(100*done/total);
            if (percent==previous) return;
            previous=percent;
            Report(94,$"Упаковка .gpsmap · {percent}%");
        });
    }

    // Work on the destination drive. The catalogue sees only the first volume,
    // so publish it last. Roll back only files created by this installation.
    private string InstallPacked(string source,string marker)
    {
        var files=new DirectoryInfo(source).GetFiles().OrderBy(f=>f.Name,StringComparer.Ordinal).ToArray();
        if (files.Length==0 || !files[0].Name.EndsWith(".gpsmap",StringComparison.Ordinal))
            throw new InvalidDataException("Проверьте тома .gpsmap");
        bool fresh=!Directory.Exists(Game);
        string parent=fresh ? Path.GetDirectoryName(Game) : Game;
        Directory.CreateDirectory(parent);
        string stage=Path.Combine(parent,".gps-"+Guid.NewGuid().ToString("N"));
        string maps=Path.Combine(Game,"maps");
        long total=files.Sum(f=>f.Length);
        Progress(95,$"Установка карты · {total/1048576d:F2} МиБ");
        string drive=Path.GetPathRoot(parent);
        if (drive?.Length==3 && new DriveInfo(drive).AvailableFreeSpace<total)
            throw new IOException("Недостаточно места в папке установки.");
        var moved=new Stack<(string From,string To)>();
        bool installed=false;
        Directory.CreateDirectory(stage);
        try
        {
            if (fresh) CopyTemplate(stage);
            string stagingMaps=Path.Combine(stage,"maps");
            CopyFiles(files,source,stagingMaps,total,marker);
            Progress(99,"Завершение установки");
            if (fresh) MoveNew(stage,Game,marker);
            else
            {
                Directory.CreateDirectory(maps);
                foreach (var file in files.Reverse())
                {
                    Check(marker);
                    string from=Path.Combine(stagingMaps,file.Name),to=Path.Combine(maps,file.Name);
                    File.Move(from,to);
                    moved.Push((from,to));
                }
            }
            installed=true;
            return Path.Combine(maps,files[0].Name);
        }
        finally
        {
            if (!installed)
                while (moved.TryPop(out var file)) File.Move(file.To,file.From);
            if (Directory.Exists(stage)) Clean(stage);
        }
    }
}
