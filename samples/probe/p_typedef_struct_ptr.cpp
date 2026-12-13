struct alignas(1) WdmLikeString {
    unsigned short Length;
    unsigned short MaximumLength;
    unsigned char Pad[4];
    void* Buffer;
};

typedef WdmLikeString* PWdmLikeString;

static void initString(PWdmLikeString s, void* buffer, unsigned short bytes) {
    s->Length = 10;
    s->MaximumLength = 12;
    s->Buffer = buffer;
}

int main() {
    WdmLikeString s;
    int data = 7;
    initString(&s, &data, 10);
    return (s.Length == 10 && s.MaximumLength == 12) ? 0 : 1;
}
