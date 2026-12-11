// Описывает параметры автора и компактный хвост EXE. Поток ZIP ограничен
// собственным диапазоном, поэтому ZIP64 смещения отсчитываются от начала архива.
using System;
using System.IO;
using System.Text;

namespace Zyl.Sfx
{
    internal enum Destination : byte { Beside, Choose, Temporary }
    internal enum Collision : byte { Ask, Replace, Newer }

    internal sealed class Package
    {
        internal Destination Destination;
        internal Collision Collision;
        internal bool Wait, Clean, Password;
        internal string Launch = "", Folder = "";
        internal long Offset, Length;
        const ulong Magic = 0x315846534c595aUL;

        internal void WriteFooter(Stream file)
        {
            long start = file.Position;
            using (var w = new BinaryWriter(file, Encoding.UTF8, true))
            {
                w.Write((byte)Destination); w.Write((byte)Collision);
                w.Write(Wait); w.Write(Clean); w.Write(Password); w.Write(Launch); w.Write(Folder);
                w.Write(Offset); w.Write(checked((int)(file.Position - start - sizeof(long)))); w.Write(Magic);
            }
        }

        internal static Package Read(Stream file)
        {
            if (file.Length < 20) return null;
            using (var r = new BinaryReader(file, Encoding.UTF8, true))
            {
                file.Position = file.Length - 8;
                if (r.ReadUInt64() != Magic) return null;
                file.Position -= 20;
                var p = new Package { Offset = r.ReadInt64() };
                int bytes = r.ReadInt32();
                if (bytes < 6 || bytes > 65536 || p.Offset < 2 || p.Offset >= file.Length - 20 - bytes)
                    throw new InvalidDataException(Texts.Invalid);
                file.Position = file.Length - 20 - bytes;
                p.Length = file.Position - p.Offset;
                p.Destination = (Destination)r.ReadByte(); p.Collision = (Collision)r.ReadByte();
                p.Wait = r.ReadBoolean(); p.Clean = r.ReadBoolean(); p.Password = r.ReadBoolean();
                if (!Enum.IsDefined(typeof(Destination), p.Destination) || !Enum.IsDefined(typeof(Collision), p.Collision))
                    throw new InvalidDataException(Texts.Invalid);
                // Ограничиваем размер строки до выделения памяти BinaryReader.
                using (var metadata = new BinaryReader(new MemoryStream(r.ReadBytes(bytes - 5))))
                {
                    p.Launch = metadata.ReadString();
                    p.Folder = metadata.ReadString();
                    if (p.Folder.Length != 0) Paths.Validate(p.Folder);
                    if (metadata.BaseStream.Position != metadata.BaseStream.Length) throw new InvalidDataException(Texts.Invalid);
                }
                if (p.Launch.Length != 0) Paths.Validate(p.Launch);
                if (p.Clean && (!p.Wait || p.Launch.Length == 0 || p.Destination != Destination.Temporary))
                    throw new InvalidDataException(Texts.Invalid);
                return p;
            }
        }
    }

    internal sealed class Segment : Stream
    {
        readonly Stream source;
        readonly long offset, size;
        long position;
        internal Segment(Stream source, long offset, long size) { this.source = source; this.offset = offset; this.size = size; }
        public override bool CanSeek => true;
        public override bool CanRead => true;
        public override bool CanWrite => false;
        public override long Length => size;
        public override long Position { get => position; set => Seek(value, SeekOrigin.Begin); }
        public override long Seek(long value, SeekOrigin origin)
        {
            long next = checked(value + (origin == SeekOrigin.Current ? position : origin == SeekOrigin.End ? size : 0));
            if (next < 0 || next > size) throw new IOException(Texts.Invalid);
            return position = next;
        }
        public override int Read(byte[] b, int index, int count)
        {
            source.Position = offset + position;
            int n = source.Read(b, index, (int)Math.Min(count, size - position)); position += n; return n;
        }
        public override void Flush() { }
        public override void SetLength(long value) { throw new NotSupportedException(); }
        public override void Write(byte[] b, int index, int count) { throw new NotSupportedException(); }
    }
}
