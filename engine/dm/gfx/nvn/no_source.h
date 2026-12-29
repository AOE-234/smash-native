// The two ways to have Metal compile while the program runs: a library from source text, and a compiler object. The finished Mac app (DM_EMBED) has neither: these calls are not in it at all.
#pragma once
#import <Metal/Metal.h>
#ifdef DM_EMBED
static inline id<MTLLibrary> nx_lib_source(id<MTLDevice> dev, NSString *source, MTLCompileOptions *options, NSError **e) {
    (void)dev; (void)source; (void)options; if (e) *e = [NSError errorWithDomain:@"nxnative.NVN.Pipeline" code:4 userInfo:@{NSLocalizedDescriptionKey: @"the finished app compiles nothing"}]; return nil;
}
static inline id<MTL4Compiler> nx_compiler(id<MTLDevice> dev, MTL4CompilerDescriptor *d, NSError **e) {
    (void)dev; (void)d; if (e) *e = [NSError errorWithDomain:@"nxnative.NVN.Pipeline" code:4 userInfo:@{NSLocalizedDescriptionKey: @"the finished app has no compiler"}]; return nil;
}
#else
static inline id<MTLLibrary> nx_lib_source(id<MTLDevice> dev, NSString *source, MTLCompileOptions *options, NSError **e) { return [dev newLibraryWithSource:source options:options error:e]; }
static inline id<MTL4Compiler> nx_compiler(id<MTLDevice> dev, MTL4CompilerDescriptor *d, NSError **e) { return [dev newCompilerWithDescriptor:d error:e]; }
#endif
