/* The link probe of the x86_64-windows archive: cmake links this
 * (crt0.o + libgs_c.a + the import DLLs) with the Task 1 recipe to
 * prove the PE link path at build time. Not a member of libgs_c.a. */
int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    return 42;
}
