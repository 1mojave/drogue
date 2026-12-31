use crate::model::FavoriteGif;

const FAVORITES: u32 = 2;

#[derive(Clone, Debug, PartialEq)]
enum Body {
    Varint(u64),
    Bytes(Vec<u8>),
    Fixed64([u8; 8]),
    Fixed32([u8; 4]),
}

type Field = (u32, Body);

fn read_varint(data: &mut &[u8]) -> Option<u64> {
    let mut value = 0u64;
    for shift in (0..64).step_by(7) {
        let (&byte, rest) = data.split_first()?;
        *data = rest;
        value |= u64::from(byte & 0x7f) << shift;
        if byte & 0x80 == 0 {
            return Some(value);
        }
    }
    None
}

fn take<'a>(data: &mut &'a [u8], count: usize) -> Option<&'a [u8]> {
    if data.len() < count {
        return None;
    }
    let (head, rest) = data.split_at(count);
    *data = rest;
    Some(head)
}

fn parse(mut data: &[u8]) -> Option<Vec<Field>> {
    let mut fields = Vec::new();
    while !data.is_empty() {
        let key = read_varint(&mut data)?;
        let body = match key & 7 {
            0 => Body::Varint(read_varint(&mut data)?),
            1 => Body::Fixed64(take(&mut data, 8)?.try_into().ok()?),
            2 => {
                let count = usize::try_from(read_varint(&mut data)?).ok()?;
                Body::Bytes(take(&mut data, count)?.to_vec())
            }
            5 => Body::Fixed32(take(&mut data, 4)?.try_into().ok()?),
            _ => return None,
        };
        fields.push(((key >> 3) as u32, body));
    }
    Some(fields)
}

fn write_varint(out: &mut Vec<u8>, mut value: u64) {
    while value >= 0x80 {
        out.push(value as u8 | 0x80);
        value >>= 7;
    }
    out.push(value as u8);
}

fn write(fields: &[Field]) -> Vec<u8> {
    let mut out = Vec::new();
    for (number, body) in fields {
        let wire = match body {
            Body::Varint(_) => 0,
            Body::Fixed64(_) => 1,
            Body::Bytes(_) => 2,
            Body::Fixed32(_) => 5,
        };
        write_varint(&mut out, u64::from(*number) << 3 | wire);
        match body {
            Body::Varint(value) => write_varint(&mut out, *value),
            Body::Bytes(bytes) => {
                write_varint(&mut out, bytes.len() as u64);
                out.extend_from_slice(bytes);
            }
            Body::Fixed64(bytes) => out.extend_from_slice(bytes),
            Body::Fixed32(bytes) => out.extend_from_slice(bytes),
        }
    }
    out
}

fn bytes(fields: &[Field], number: u32) -> Option<&[u8]> {
    fields.iter().rev().find_map(|(n, body)| match body {
        Body::Bytes(bytes) if *n == number => Some(bytes.as_slice()),
        _ => None,
    })
}

fn varint(fields: &[Field], number: u32) -> u64 {
    fields
        .iter()
        .rev()
        .find_map(|(n, body)| match body {
            Body::Varint(value) if *n == number => Some(*value),
            _ => None,
        })
        .unwrap_or_default()
}

fn text(fields: &[Field], number: u32) -> String {
    bytes(fields, number).map(|b| String::from_utf8_lossy(b).into_owned()).unwrap_or_default()
}

pub fn favorites(settings: &[u8]) -> Option<Vec<FavoriteGif>> {
    let root = parse(settings)?;
    let Some(section) = bytes(&root, FAVORITES) else {
        return Some(Vec::new());
    };
    let mut gifs = Vec::new();
    for (number, body) in parse(section)? {
        let Body::Bytes(entry) = body else { continue };
        if number != 1 {
            continue;
        }
        let entry = parse(&entry)?;
        let detail = parse(bytes(&entry, 2).unwrap_or_default())?;
        gifs.push(FavoriteGif {
            url: text(&entry, 1),
            video: varint(&detail, 1) == 2,
            src: text(&detail, 2),
            width: varint(&detail, 3) as u32,
            height: varint(&detail, 4) as u32,
            order: varint(&detail, 5) as u32,
        });
    }
    gifs.sort_by_key(|gif| std::cmp::Reverse(gif.order));
    Some(gifs)
}

pub fn with_favorite(settings: &[u8], gif: &FavoriteGif, add: bool) -> Option<Vec<u8>> {
    let next = favorites(settings)?.iter().map(|gif| gif.order).max().unwrap_or(0) + 1;
    let mut root = parse(settings)?;
    let mut section = parse(bytes(&root, FAVORITES).unwrap_or_default())?;
    section.retain(|(number, body)| match body {
        Body::Bytes(entry) if *number == 1 => {
            parse(entry).is_none_or(|entry| text(&entry, 1) != gif.url)
        }
        _ => true,
    });
    if add {
        let detail = write(&[
            (1, Body::Varint(if gif.video { 2 } else { 1 })),
            (2, Body::Bytes(gif.src.clone().into_bytes())),
            (3, Body::Varint(gif.width.into())),
            (4, Body::Varint(gif.height.into())),
            (5, Body::Varint(next.into())),
        ]);
        let entry = write(&[(1, Body::Bytes(gif.url.clone().into_bytes())), (2, Body::Bytes(detail))]);
        section.push((1, Body::Bytes(entry)));
    }
    let section = Body::Bytes(write(&section));
    match root.iter().rposition(|(number, _)| *number == FAVORITES) {
        Some(index) => root[index].1 = section,
        None => root.push((FAVORITES, section)),
    }
    Some(write(&root))
}

#[cfg(test)]
mod tests {
    use super::*;

    fn gif(name: &str) -> FavoriteGif {
        FavoriteGif {
            url: format!("https://tenor.com/view/{name}"),
            src: format!("https://media.tenor.com/{name}.mp4"),
            video: true,
            width: 320,
            height: 240,
            order: 0,
        }
    }

    #[test]
    fn adds_reads_and_removes() {
        let one = with_favorite(&[], &gif("a"), true).unwrap();
        let two = with_favorite(&one, &gif("b"), true).unwrap();
        let read = favorites(&two).unwrap();
        assert_eq!(read.len(), 2);
        assert_eq!(read[0].url, gif("b").url);
        assert_eq!((read[0].width, read[0].height, read[0].video), (320, 240, true));
        let removed = favorites(&with_favorite(&two, &gif("b"), false).unwrap()).unwrap();
        assert_eq!(removed.len(), 1);
        assert_eq!(removed[0].url, gif("a").url);
    }

    #[test]
    fn keeps_unrelated_settings() {
        let other = write(&[(1, Body::Bytes(vec![8, 5])), (9, Body::Varint(300)), (7, Body::Fixed32([1, 2, 3, 4]))]);
        let changed = with_favorite(&other, &gif("a"), true).unwrap();
        let fields = parse(&changed).unwrap();
        assert_eq!(&fields[..3], &parse(&other).unwrap()[..]);
        assert_eq!(write(&fields), changed);
    }

    #[test]
    fn adding_twice_keeps_one() {
        let once = with_favorite(&[], &gif("a"), true).unwrap();
        let twice = with_favorite(&once, &gif("a"), true).unwrap();
        assert_eq!(favorites(&twice).unwrap().len(), 1);
    }

    #[test]
    fn rejects_broken_data() {
        assert!(favorites(&[0x12, 0xff]).is_none());
        assert!(with_favorite(&[0xff], &gif("a"), true).is_none());
    }
}
