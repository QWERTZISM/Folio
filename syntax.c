#include "syntax.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <json-c/json.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

/*
 * Folio's syntax engine is deliberately a small, data-driven lexer rather
 * than a collection of per-language parsers.  A language definition says
 * which comments and strings exist and which words are keywords/types;
 * the shared scanner handles numbers, operators, functions, markup,
 * key/value files, CSS, JSON, Markdown and diffs.  That keeps the editor
 * native and lightweight while covering the long tail of languages, and
 * the same definition format is exposed to users as JSON.
 */

enum {
    FLAG_CASE_INSENSITIVE = 1u << 0,
    FLAG_PREPROCESSOR = 1u << 1,
    FLAG_MARKUP = 1u << 2,
    FLAG_KEY_VALUE = 1u << 3,
    FLAG_JSON = 1u << 4,
    FLAG_CSS = 1u << 5,
    FLAG_MARKDOWN = 1u << 6,
    FLAG_DIFF = 1u << 7,
    FLAG_CHAR_LITERAL = 1u << 8,
    FLAG_VARIABLES = 1u << 9,
    FLAG_ANNOTATIONS = 1u << 10,
    FLAG_HYPHEN_IDENT = 1u << 11,
    FLAG_PRIME_IDENT = 1u << 12,
    FLAG_NO_ESCAPE = 1u << 13,
    FLAG_NO_ESCAPE_BACKTICK = 1u << 14,
    FLAG_LINE_COMMENT_AT_START = 1u << 15,
    FLAG_PLAIN = 1u << 16,
    /* Document (prose) languages; all imply FLAG_MARKDOWN's scanner. */
    FLAG_DOC_EQ_HEADINGS = 1u << 17,   /* = Title (AsciiDoc, Typst) */
    FLAG_DOC_STAR_HEADINGS = 1u << 18, /* * Title (Org) */
    FLAG_DOC_ORG = 1u << 19,           /* #+KEYWORD, =code=, ~code~, [[links]] */
    FLAG_DOC_RST = 1u << 20,           /* .. directive::, ``code``, underlines */
    FLAG_DOC_TEXTILE = 1u << 21,       /* h1. Title, bc. blocks */
    FLAG_DOC_HASH_FUNCS = 1u << 22     /* #func(...) calls (Typst) */
};

#define MAX_LINE_COMMENTS 3
#define MAX_BLOCK_COMMENTS 4
#define MAX_STRING_PAIRS 6
#define MAX_CUSTOM_LANGUAGES 64
#define MAX_OWNED_STRINGS 40

typedef struct {
    const char *start;
    const char *end;
} SyntaxPair;

typedef struct {
    int mode;
    const char *name;
    const char *id;
    const char *extensions; /* space-separated, without the leading dot */
    const char *filenames;  /* space-separated exact basenames */
    const char *keywords;
    const char *types;
    const char *constants;
    const char *classic; /* CUI classic-editor language, or NULL */
    const char *line_comments[MAX_LINE_COMMENTS];
    SyntaxPair blocks[MAX_BLOCK_COMMENTS];
    SyntaxPair strings[MAX_STRING_PAIRS];
    unsigned flags;
    int custom;
    char *owned[MAX_OWNED_STRINGS];
    int owned_count;
} Language;

static const char *const COMMON_KEYWORDS =
    "if else elif elsif for foreach while do switch case default break continue "
    "return goto try catch finally throw throws except raise yield await async "
    "class struct union enum typedef namespace using import from export package "
    "const let var fn func def function lambda public private protected static "
    "extern inline volatile restrict sizeof typeof match impl trait use mod pub "
    "unsafe mut move as in is not and or new delete with pass assert defer select "
    "go range self super this then fi end local until repeat begin rescue ensure "
    "where when of on by to at into over under between through before after "
    "extends implements interface abstract final virtual override sealed internal "
    "open data object companion init constructor destructor operator implicit "
    "explicit friend template typename concept requires co_await co_yield "
    "co_return synchronized transient native strictfp instanceof module exports "
    "opens permits record sealed vararg yield";
static const char *const COMMON_TYPES =
    "void bool boolean char short int long float double signed unsigned size_t "
    "ssize_t uint8_t uint16_t uint32_t uint64_t int8_t int16_t int32_t int64_t "
    "string str i8 i16 i32 i64 i128 u8 u16 u32 u64 u128 usize isize f16 f32 f64 "
    "byte object any number String Object Integer List Map Array Promise Record "
    "Option Result Box Vec Error Date RegExp Symbol BigInt";
static const char *const COMMON_CONSTANTS =
    "true false null nil none None True False NULL nullptr undefined NaN Infinity "
    "inf nan yes no on off";

#define KW_C "auto register restrict _Bool _Complex _Imaginary _Atomic _Generic _Noreturn _Static_assert _Thread_local alignas alignof constexpr decltype noexcept nullptr static_assert thread_local concept requires co_await co_yield co_return virtual friend template typename operator explicit mutable"
#define TY_C "FILE va_list ptrdiff_t wchar_t char16_t char32_t intptr_t uintptr_t intmax_t uintmax_t"
#define KW_JS "arguments debugger eval get set of static get set constructor extends super this new delete in instanceof typeof void yield async await function class const let var import export from default"
#define TY_JS "string number boolean any unknown never void Promise Array Record Map Set WeakMap WeakSet Date RegExp Error Symbol BigInt"
#define KW_PY "False None True and as assert async await break class continue def del elif else except finally for from global if import in is lambda nonlocal not or pass raise return try while with yield match case type"
#define TY_PY "int float complex str bool list dict tuple set frozenset bytes bytearray memoryview object type"
#define KW_RUST "as async await break const continue crate dyn else enum extern false fn for if impl in let loop match mod move mut pub ref return self Self static struct super trait true type unsafe use where while union macro_rules"
#define TY_RUST "i8 i16 i32 i64 i128 isize u8 u16 u32 u64 u128 usize f32 f64 bool char str String Vec Option Result Box"
#define KW_GO "break case chan const continue default defer else fallthrough for func go goto if import interface map package range return select struct switch type var"
#define TY_GO "bool byte complex64 complex128 error float32 float64 int int8 int16 int32 int64 rune string uint uint8 uint16 uint32 uint64 uintptr any comparable"
#define KW_SHELL "if then else elif fi case esac for while until do done function select time coproc in return break continue exit export local readonly declare typeset let shift set unset source alias unalias bg fg jobs kill wait trap eval exec test echo printf cd pwd pushd popd dirs history fc getopts hash help type command builtin enable"
#define KW_SQL "select from where and or not in is as on join inner left right full outer cross natural using group by order having limit offset fetch first next rows only union all intersect except distinct insert into values update set delete create table view index unique primary key foreign references constraint check default alter add drop column rename to if exists cascade restrict truncate begin commit rollback transaction savepoint with recursive case when then else end like ilike between asc desc nulls over partition window filter within returning conflict do nothing replace explain analyze grant revoke materialized temporary temp schema database trigger function procedure returns language declare lateral cast any some qualify pivot unpivot summarize pragma vacuum attach detach copy show describe"
#define TY_SQL "integer int smallint bigint tinyint hugeint decimal numeric real float double precision boolean bool char varchar text string date time timestamp timestamptz interval uuid json jsonb blob bytea serial bigserial money xml array map struct"
#define KW_HTML "html head body title meta link script style div span p a img ul ol li table tr td th form input button select option textarea label header footer main nav section article aside h1 h2 h3 h4 h5 h6"
#define KW_CSS "important media supports keyframes font-face import charset namespace page layer container property counter-style color-profile position-try"
#define KW_JAVA "abstract assert boolean break byte case catch char class const continue default do double else enum exports extends final finally float for goto if implements import instanceof int interface long module native new package permits private protected public record requires return sealed short static strictfp super switch synchronized this throw throws transient transitive try uses var void volatile while yield"
#define KW_PHP "abstract and array as break callable case catch class clone const continue declare default do echo else elseif empty enddeclare endfor endforeach endif endswitch endwhile extends final finally fn for foreach function global goto if implements include include_once instanceof insteadof interface isset list match namespace new or print private protected public require require_once return static switch throw trait try unset use var while xor yield from enum readonly"
#define KW_RUBY "alias and begin BEGIN break case class def defined do else elsif end END ensure false for if in module next nil not or redo rescue retry return self super then true undef unless until when while yield require require_relative attr_accessor attr_reader attr_writer lambda proc"
#define KW_LUA "and break do else elseif end false for function goto if in local nil not or repeat return then true until while pairs ipairs require setmetatable getmetatable pcall xpcall error assert print tostring tonumber type select rawget rawset rawequal"
#define KW_YAML "true false null yes no on off"
#define KW_NIX "assert else if in inherit let or rec then with builtins derivation import map filter foldl length head tail elemAt attrNames attrValues hasAttr getAttr removeAttrs listToAttrs concatLists concatStringsSep"

#define LINE_NONE {NULL}
#define LINE_C {"//"}
#define LINE_HASH {"#"}
#define LINE_DASH {"--"}
#define LINE_SEMI {";"}
#define LINE_PERCENT {"%"}
#define LINE_BANG {"!"}
#define BLOCK_NONE {{NULL,NULL}}
#define BLOCK_C {{"/*","*/"}}
#define BLOCK_HTML {{"<!--","-->"}}
#define BLOCK_LUA {{"--[[","]]"}}
#define BLOCK_HASKELL {{"{-","-}"}}
#define BLOCK_OCAML {{"(*","*)"}}
#define BLOCK_LISP {{"#|","|#"}}
#define BLOCK_POWERSHELL {{"<#","#>"}}
#define STR_NONE {{NULL,NULL}}
#define STR_DQ {{"\"","\""}}
#define STR_DQ_SQ {{"\"","\""},{"'","'"}}
#define STR_C {{"\"","\""},{"'","'"}}
#define STR_JS {{"\"","\""},{"'","'"},{"`","`"}}
#define STR_PY {{"\"\"\"","\"\"\""},{"'''","'''"},{"\"","\""},{"'","'"}}
#define STR_RUST {{"r#\"","\"#"},{"r\"","\""},{"\"","\""}}
#define STR_GO {{"\"","\""},{"`","`"}}
#define STR_SQL {{"'","'"},{"\"","\""},{"`","`"}}
#define STR_LUA {{"[[","]]"},{"\"","\""},{"'","'"}}
#define STR_PHP {{"\"","\""},{"'","'"}}
#define STR_RUBY {{"\"","\""},{"'","'"},{"`","`"}}
#define STR_CMAKE {{"\"","\""}}

#define KW_MARKUP_TAGS KW_HTML " template slot component"


/*
 * Field order: mode, name, id, extensions, filenames, keywords, types,
 * constants, classic, line comments, block comments, strings, flags.
 * Modes 0..20 are historical and must not be renumbered.
 */
static const Language BUILTINS[] = {
    {0,"Auto","auto",NULL,NULL,NULL,NULL,NULL,"text",LINE_NONE,BLOCK_NONE,STR_NONE,FLAG_PLAIN,0,{0},0},
    {1,"C","c","c h i","",KW_C,TY_C,NULL,"c",LINE_C,BLOCK_C,STR_C,FLAG_PREPROCESSOR|FLAG_CHAR_LITERAL,0,{0},0},
    {2,"C++","cpp","cpp cxx cc cp c++ hpp hh hxx h++ ixx cppm cxxm","",KW_C " class namespace public private protected virtual friend template typename new delete this operator try catch throw using constexpr noexcept nullptr static_assert concept requires",TY_C " string vector map unordered_map set unordered_set shared_ptr unique_ptr weak_ptr optional variant",NULL,"cpp",LINE_C,BLOCK_C,{{"R\"("," )\""},{"\"","\""},{"'","'"}},FLAG_PREPROCESSOR|FLAG_CHAR_LITERAL,0,{0},0},
    {3,"Python","python","py pyw pyi pyx pxd gyp gypi smk","SConstruct SConscript Snakefile wscript",KW_PY,TY_PY,"True False None","python",LINE_HASH,BLOCK_NONE,STR_PY,0,0,{0},0},
    {4,"JavaScript","javascript","js mjs cjs jsx","",KW_JS,TY_JS,"true false null undefined NaN Infinity","js",LINE_C,BLOCK_C,STR_JS,FLAG_ANNOTATIONS,0,{0},0},
    {5,"TypeScript","typescript","ts mts cts tsx d.ts","",KW_JS " interface type enum namespace declare abstract readonly keyof infer is satisfies",TY_JS,NULL,"ts",LINE_C,BLOCK_C,STR_JS,FLAG_ANNOTATIONS,0,{0},0},
    {6,"Rust","rust","rs","",KW_RUST,TY_RUST,"true false None Some Ok Err","rust",LINE_C,BLOCK_C,STR_RUST,FLAG_CHAR_LITERAL|FLAG_ANNOTATIONS,0,{0},0},
    {7,"Go","go","go","go.mod go.sum go.work",KW_GO,TY_GO,"true false nil iota","go",LINE_C,BLOCK_C,STR_GO,FLAG_CHAR_LITERAL|FLAG_NO_ESCAPE_BACKTICK,0,{0},0},
    {8,"JSON","json","json jsonc json5 jsonl ndjson geojson topojson ipynb webmanifest har avsc sarif","composer.json package.json tsconfig.json .babelrc .eslintrc .prettierrc .swcrc .stylelintrc .watchmanconfig flake.lock",NULL,NULL,"true false null","json",LINE_NONE,BLOCK_NONE,STR_DQ,FLAG_JSON,0,{0},0},
    {9,"Shell","shellscript","sh bash zsh ksh mksh ash dash",".bashrc .zshrc .zshenv .zlogin .zlogout .profile .bash_profile .bash_aliases .bash_logout .zprofile .xinitrc .xprofile .xsession PKGBUILD APKBUILD makepkg.conf",KW_SHELL,NULL,"true false","shell",LINE_HASH,BLOCK_NONE,STR_DQ_SQ,FLAG_VARIABLES,0,{0},0},
    {10,"HTML","html","html htm xhtml shtml","",KW_HTML,NULL,NULL,NULL,LINE_NONE,BLOCK_HTML,STR_DQ_SQ,FLAG_MARKUP,0,{0},0},
    {11,"CSS","css","css","",KW_CSS,NULL,NULL,NULL,LINE_NONE,BLOCK_C,STR_DQ_SQ,FLAG_CSS|FLAG_HYPHEN_IDENT,0,{0},0},
    {12,"Markdown","markdown","md markdown mdx mkd","README CHANGELOG",NULL,NULL,NULL,NULL,LINE_NONE,BLOCK_HTML,STR_NONE,FLAG_MARKDOWN,0,{0},0},
    {13,"Java","java","java","",KW_JAVA,"String Integer Long Double Float Boolean Byte Short Character Object List Map Set Optional",NULL,NULL,LINE_C,BLOCK_C,STR_C,FLAG_ANNOTATIONS|FLAG_CHAR_LITERAL,0,{0},0},
    {14,"PHP","php","php php3 php4 php5 phps phtml","",KW_PHP,"int float string bool array object iterable callable mixed void never",NULL,NULL,{"//","#"},BLOCK_C,STR_PHP,FLAG_VARIABLES,0,{0},0},
    {15,"Ruby","ruby","rb rake gemspec ru rabl jbuilder thor podspec","Gemfile Rakefile Podfile Brewfile Vagrantfile Fastfile Appfile Dangerfile Guardfile Berksfile Capfile",KW_RUBY,NULL,"true false nil self",NULL,LINE_HASH,{{"=begin","=end"}},STR_RUBY,FLAG_VARIABLES|FLAG_ANNOTATIONS,0,{0},0},
    {16,"Lua","lua","lua","",KW_LUA,NULL,"true false nil",NULL,LINE_DASH,BLOCK_LUA,STR_LUA,0,0,{0},0},
    {17,"SQL","sql","sql ddl dml","",KW_SQL,TY_SQL,"null true false","sql",LINE_DASH,BLOCK_C,STR_SQL,FLAG_CASE_INSENSITIVE,0,{0},0},
    {18,"YAML","yaml","yaml yml",".yamllint .clang-format .clang-tidy .clangd .gemrc .travis.yml CITATION.cff yarn.lock pnpm-lock.yaml",KW_YAML,NULL,"true false null yes no on off",NULL,LINE_HASH,BLOCK_NONE,STR_DQ_SQ,FLAG_KEY_VALUE|FLAG_HYPHEN_IDENT,0,{0},0},
    {19,"Nix","nix","nix","flake.nix default.nix shell.nix",KW_NIX,NULL,"true false null",NULL,LINE_HASH,BLOCK_C,{{"''","''"},{"\"","\""}},FLAG_HYPHEN_IDENT,0,{0},0},
    {20,"Plain text","plaintext","txt text log","LICENSE COPYING NOTICE AUTHORS",NULL,NULL,NULL,"text",LINE_NONE,BLOCK_NONE,STR_NONE,FLAG_PLAIN,0,{0},0},
    {21,"Generic","generic",NULL,NULL,COMMON_KEYWORDS,COMMON_TYPES,COMMON_CONSTANTS,NULL,{"//","#"},BLOCK_C,STR_JS,FLAG_ANNOTATIONS|FLAG_VARIABLES,0,{0},0},
    {22,"C#","csharp","cs csx","",KW_JAVA " namespace using internal sealed override readonly ref out in params delegate event operator implicit explicit unsafe fixed lock foreach get set add remove value where select from group join orderby ascending descending", "string int long double float decimal bool byte char object var dynamic Task List Dictionary IEnumerable",NULL,NULL,LINE_C,BLOCK_C,{{"$\"","\""},{"@\"","\""},{"\"","\""},{"'","'"}},FLAG_PREPROCESSOR|FLAG_ANNOTATIONS|FLAG_CHAR_LITERAL,0,{0},0},
    {23,"Kotlin","kotlin","kt kts","", "package import class interface object fun val var if else when for while do return break continue try catch finally throw as is in out data sealed enum annotation companion init constructor by lazy lateinit suspend inline noinline crossinline reified operator infix external internal private protected public open final abstract override lateinit tailrec vararg dynamic", "Int Long Double Float Boolean Char String Byte Short Unit Any Nothing List Map Set Array",NULL,NULL,LINE_C,BLOCK_C,{{"\"\"\"","\"\"\""},{"\"","\""},{"'","'"}},FLAG_ANNOTATIONS|FLAG_CHAR_LITERAL,0,{0},0},
    {24,"Scala","scala","scala sc sbt","build.sbt", "package import class trait object def val var type private protected override sealed abstract final implicit lazy given using enum extension export inline opaque transparent end then do for while if else match case try catch finally throw return new this super with extends", "Int Long Double Float Boolean Char String Byte Short Unit Any AnyRef AnyVal Nothing Null List Map Set Seq Option Either",NULL,NULL,LINE_C,BLOCK_C,{{"\"\"\"","\"\"\""},{"\"","\""},{"'","'"}},FLAG_ANNOTATIONS|FLAG_CHAR_LITERAL,0,{0},0},
    {25,"Groovy","groovy","groovy gradle gvy gy gsh","build.gradle settings.gradle Jenkinsfile", KW_JAVA " def trait in as",NULL,NULL,NULL,LINE_C,BLOCK_C,{{"'''","'''"},{"\"\"\"","\"\"\""},{"\"","\""},{"'","'"}},FLAG_ANNOTATIONS,0,{0},0},
    {26,"Swift","swift","swift","Package.swift", "import class struct enum protocol extension func var let if else for while repeat switch case default break continue return throw throws rethrows try catch guard defer do in where as is nil true false self Self super init deinit subscript associatedtype typealias indirect mutating nonmutating convenience dynamic final lazy optional override required static weak unowned fileprivate private internal public open actor async await", "Int Double Float Bool String Character Array Dictionary Set Optional Result Error Void",NULL,NULL,LINE_C,BLOCK_C,{{"\"\"\"","\"\"\""},{"\"","\""}},FLAG_ANNOTATIONS,0,{0},0},
    {27,"Objective-C","objective-c","m mm","", KW_C " interface implementation protocol end property synthesize dynamic selector encode synchronized autoreleasepool try catch finally throw",TY_C " NSString NSInteger NSUInteger CGFloat BOOL id SEL Class",NULL,NULL,LINE_C,BLOCK_C,STR_C,FLAG_PREPROCESSOR|FLAG_ANNOTATIONS|FLAG_CHAR_LITERAL,0,{0},0},
    {28,"Dart","dart","dart","pubspec.yaml", "import export library part class mixin extension enum typedef abstract as async await break case catch const continue covariant default deferred do dynamic else enum extends external factory false final finally for Function get hide if implements in interface is late library mixin new null of on operator part required rethrow return sealed set show static super switch sync this throw true try type typedef var void when while with yield base", "int double num bool String List Map Set Future Stream Object dynamic void Never",NULL,NULL,LINE_C,BLOCK_C,{{"'''","'''"},{"\"\"\"","\"\"\""},{"\"","\""},{"'","'"}},FLAG_ANNOTATIONS,0,{0},0},
    {29,"Zig","zig","zig zon","build.zig build.zig.zon", "addrspace align allowzero and anyframe anytype asm async await break callconv catch comptime const continue defer else enum errdefer error export extern false fn for if inline linksection noalias noinline nosuspend null opaque or orelse packed pub resume return linksection struct suspend switch test threadlocal true try type undefined union unreachable usingnamespace var volatile while", "void bool noreturn type error i8 i16 i32 i64 i128 isize u8 u16 u32 u64 u128 usize f16 f32 f64 f80 f128 c_char c_short c_int c_long",NULL,NULL,LINE_C,BLOCK_NONE,STR_C,FLAG_ANNOTATIONS|FLAG_CHAR_LITERAL,0,{0},0},
    {30,"Nim","nim","nim nims nimble","", "addr and as asm atomic bind block break case cast concept const continue converter defer defined discard distinct div do elif else end enum except export finally for from func generic if import in include interface is isnot iterator let macro method mixin mod nil not notin object of or out proc ptr raise ref result return shl shr static struct subtype template try tuple type using var when while xor yield", "int int8 int16 int32 int64 uint uint8 uint16 uint32 uint64 float float32 float64 bool char string seq array set Table",NULL,NULL,LINE_HASH,{{"#[","]#"}},{{"\"\"\"","\"\"\""},{"\"","\""},{"'","'"}},0,0,{0},0},
    {31,"Crystal","crystal","cr ecr","shard.yml", KW_RUBY " lib fun type struct union enum annotation macro verbatim private protected abstract def end require",NULL,NULL,NULL,LINE_HASH,BLOCK_NONE,STR_RUBY,FLAG_VARIABLES|FLAG_ANNOTATIONS,0,{0},0},
    {32,"D","d","d di","dub.json dub.sdl", KW_C " class interface struct union enum template mixin import module package public private protected static final abstract override synchronized deprecated unittest debug version invariant body out in pure nothrow safe trusted system",TY_C " string wstring dstring bool byte ubyte short ushort int uint long ulong float double real char wchar dchar",NULL,NULL,LINE_C,{{"/*","*/"},{"/+","+/" }},{{"\"","\""},{"'","'"},{"`","`"}},FLAG_ANNOTATIONS|FLAG_CHAR_LITERAL,0,{0},0},
    {33,"V","v","v vsh vv","v.mod", "module import pub mut const struct enum interface union type fn return if else for in match select defer go spawn unsafe shared atomic lock rlock asm sizeof typeof is as or else true false none", "int i8 i16 i32 i64 isize u8 u16 u32 u64 usize f32 f64 bool string rune byte void",NULL,NULL,LINE_C,BLOCK_C,STR_DQ_SQ,FLAG_ANNOTATIONS,0,{0},0},
    {34,"Odin","odin","odin","", "package import foreign proc struct enum union bit_field bit_set map dynamic distinct typeid using when where if else for switch case break continue fallthrough return defer do in not_in cast transmute auto_cast context nil true false", "bool b8 b16 b32 b64 int i8 i16 i32 i64 i128 uint u8 u16 u32 u64 u128 uintptr f16 f32 f64 string cstring rune byte",NULL,NULL,LINE_C,BLOCK_C,{{"\"","\""},{"'","'"},{"`","`"}},FLAG_ANNOTATIONS|FLAG_CHAR_LITERAL|FLAG_NO_ESCAPE_BACKTICK,0,{0},0},
    {35,"Perl","perl","pl pm perl t","Makefile.PL Build.PL", "sub my our local state use no package return if elsif else unless while until for foreach next last redo goto die warn print say given when default try catch finally require import bless ref scalar keys values push pop shift unshift split join map grep sort reverse length substr index sprintf chomp defined undef wantarray caller",NULL,NULL,NULL,LINE_HASH,{{"=pod","=cut"}},STR_DQ_SQ,FLAG_VARIABLES,0,{0},0},
    {36,"R","r","r rprofile","DESCRIPTION NAMESPACE", "if else repeat while function for in next break TRUE FALSE NULL Inf NaN NA NA_integer_ NA_real_ NA_complex_ NA_character_ library require attach detach source setwd getwd print cat paste paste0 sprintf length nrow ncol dim names colnames rownames apply lapply sapply vapply mapply tapply data.frame matrix list vector factor",NULL,"TRUE FALSE NULL Inf NaN NA",NULL,LINE_HASH,BLOCK_NONE,STR_DQ_SQ,0,0,{0},0},
    {37,"Julia","julia","jl","Project.toml Manifest.toml", "baremodule begin break catch const continue do else elseif end export false finally for function global if import let local macro module mutable primitive quote return struct true try using where while abstract type isa in", "Int Int8 Int16 Int32 Int64 Int128 UInt UInt8 UInt16 UInt32 UInt64 UInt128 Float16 Float32 Float64 Bool Char String Symbol Array Dict Set Tuple NamedTuple Vector Matrix",NULL,NULL,LINE_HASH,{{"#=","=#"}},{{"\"\"\"","\"\"\""},{"\"","\""},{"'","'"}},FLAG_ANNOTATIONS|FLAG_CHAR_LITERAL,0,{0},0},
    {38,"MATLAB","matlab","m","", "function end if elseif else for while switch case otherwise try catch return break continue global persistent classdef properties methods events enumeration arguments parfor spmd",NULL,"true false pi inf nan eps",NULL,LINE_PERCENT,{{"%{","%}"}},STR_DQ_SQ,0,0,{0},0},
    {39,"Tcl","tcl","tcl tk exp","", "proc set unset variable global upvar if elseif else switch foreach while for break continue return catch error throw try finally namespace eval variable array dict list lappend lindex llength lrange lreplace lsearch lset lsort string expr format scan regexp regsub subst uplevel info rename",NULL,NULL,NULL,LINE_HASH,BLOCK_NONE,STR_DQ,FLAG_VARIABLES,0,{0},0},
    {40,"Erlang","erlang","erl hrl escript","rebar.config", "after and andalso band begin bnot bor bsl bsr bxor case catch cond div end fun if let not of or orelse query receive rem try when xor maybe else module export import record define include ifdef ifndef endif",NULL,"true false undefined ok error",NULL,LINE_PERCENT,BLOCK_NONE,STR_DQ,FLAG_ANNOTATIONS,0,{0},0},
    {41,"Elixir","elixir","ex exs eex heex leex","mix.exs .formatter.exs", "defmodule defmodule def defp defmacro defmacrop defprotocol defimpl defrecord defdelegate defexception defstruct alias import require use if unless case cond when and or not in fn do end try catch rescue after receive send spawn link monitor exit raise throw",NULL,"true false nil",NULL,LINE_HASH,BLOCK_NONE,{{"\"\"\"","\"\"\""},{"'''","'''"},{"\"","\""},{"'","'"}},FLAG_ANNOTATIONS,0,{0},0},
    {42,"Haskell","haskell","hs lhs hsc cabal","cabal.project stack.yaml", "as case class data default deriving do else foreign hiding if import in infix infixl infixr instance let module newtype of qualified then type where forall family role pattern proc rec mdo", "Int Integer Float Double Bool Char String Maybe Either IO List",NULL,NULL,LINE_DASH,BLOCK_HASKELL,STR_C,FLAG_PRIME_IDENT|FLAG_CHAR_LITERAL,0,{0},0},
    {43,"OCaml","ocaml","ml mli mly mll","dune dune-project", "and as assert asr begin class constraint do done downto else end exception external false for fun function functor if in include inherit initializer land lazy let lor lsl lsr lxor match method mod module mutable new nonrec object of open or private rec sig struct then to true try type val virtual when while with", "int float bool char string unit list array option result ref",NULL,NULL,LINE_NONE,BLOCK_OCAML,STR_C,FLAG_PRIME_IDENT|FLAG_CHAR_LITERAL,0,{0},0},
    {44,"F#","fsharp","fs fsx fsi","", "abstract and as assert base begin class default delegate do done downcast downto elif else end exception extern false finally fixed for fun function global if in inherit inline interface internal lazy let match member module mutable namespace new null of open or override private public rec return sig static struct then to true try type unit upcast use val void when while with yield async await", "int int64 float double decimal bool char string unit list array option Result Async Task",NULL,NULL,LINE_C,BLOCK_OCAML,{{"\"\"\"","\"\"\""},{"\"","\""},{"'","'"}},FLAG_ANNOTATIONS|FLAG_CHAR_LITERAL,0,{0},0},
    {45,"Clojure","clojure","clj cljs cljc edn","project.clj deps.edn bb.edn", "def defn defmacro defmethod defmulti defprotocol defrecord deftype fn let if do quote var recur throw try catch finally loop recur new set monitor-enter monitor-exit ns in-ns require import refer use alias declare",NULL,"true false nil",NULL,LINE_SEMI,BLOCK_NONE,STR_DQ,FLAG_HYPHEN_IDENT,0,{0},0},
    {46,"Lisp","lisp","lisp lsp cl el",".emacs init.el", "defun defmacro defvar defparameter defconstant let let* lambda if cond case when unless progn prog1 prog2 loop do dolist dotimes return block tagbody go catch throw unwind-protect handler-case restart-case quote quasiquote unquote setq setf incf decf push pop car cdr cons list append mapcar apply funcall",NULL,"t nil true false",NULL,LINE_SEMI,BLOCK_LISP,STR_DQ,FLAG_HYPHEN_IDENT,0,{0},0},
    {47,"Scheme","scheme","scm ss sld sls","", "define lambda let let* letrec if cond case when unless begin set quote quasiquote unquote unquote-splicing define-record-type define-syntax syntax-rules import export library",NULL,"#t #f true false",NULL,LINE_SEMI,{{"#|","|#"}},STR_DQ,FLAG_HYPHEN_IDENT,0,{0},0},
    {48,"Solidity","solidity","sol","foundry.toml hardhat.config.js", "pragma solidity contract interface library abstract is function modifier event error struct enum mapping address payable public private internal external view pure virtual override immutable constant returns return if else for while do break continue try catch emit revert require assert assembly unchecked new delete type", "address bool string bytes byte int uint int8 int16 int32 int64 int128 int256 uint8 uint16 uint32 uint64 uint128 uint256",NULL,NULL,LINE_C,BLOCK_C,STR_DQ_SQ,FLAG_ANNOTATIONS,0,{0},0},
    {49,"XML","xml","xml xsd xsl xslt svg rss atom plist storyboard xib csproj fsproj vbproj vcxproj props targets config nuspec resx xaml axaml wxs wxi kml gpx xliff xlf mxml tmx tld dtd ent mod opml wsdl xul fxml","",KW_HTML,NULL,NULL,NULL,LINE_NONE,BLOCK_HTML,STR_DQ_SQ,FLAG_MARKUP,0,{0},0},
    {50,"SCSS","scss","scss","",KW_CSS " if else for each while function mixin include extend return content use forward at-root debug warn error",NULL,"true false null",NULL,LINE_C,BLOCK_C,STR_DQ_SQ,FLAG_CSS|FLAG_HYPHEN_IDENT|FLAG_VARIABLES,0,{0},0},
    {51,"Less","less","less","",KW_CSS " when each",NULL,"true false",NULL,LINE_C,BLOCK_C,STR_DQ_SQ,FLAG_CSS|FLAG_HYPHEN_IDENT|FLAG_VARIABLES,0,{0},0},
    {52,"Sass","sass","sass","",KW_CSS " if else for each while function mixin include extend return content use forward",NULL,"true false null",NULL,LINE_C,BLOCK_C,STR_DQ_SQ,FLAG_CSS|FLAG_HYPHEN_IDENT|FLAG_VARIABLES,0,{0},0},
    {53,"TOML","toml","toml","Cargo.toml Cargo.lock pyproject.toml poetry.lock uv.lock Pipfile rustfmt.toml .rustfmt.toml taplo.toml",NULL,NULL,"true false",NULL,LINE_HASH,BLOCK_NONE,{{"\"\"\"","\"\"\""},{"'''","'''"},{"\"","\""},{"'","'"}},FLAG_KEY_VALUE|FLAG_HYPHEN_IDENT,0,{0},0},
    {54,"INI","ini","ini cfg conf properties editorconfig gitconfig gitmodules npmrc yarnrc",".editorconfig .gitconfig .gitmodules .npmrc .yarnrc",NULL,NULL,"true false yes no on off",NULL,{";","#"},BLOCK_NONE,STR_DQ_SQ,FLAG_KEY_VALUE|FLAG_HYPHEN_IDENT,0,{0},0},
    {55,"Dockerfile","dockerfile","dockerfile containerfile","Dockerfile Containerfile Earthfile", "FROM RUN CMD LABEL MAINTAINER EXPOSE ENV ADD COPY ENTRYPOINT VOLUME USER WORKDIR ARG ONBUILD STOPSIGNAL HEALTHCHECK SHELL",NULL,NULL,NULL,LINE_HASH,BLOCK_NONE,STR_DQ_SQ,FLAG_VARIABLES,0,{0},0},
    {56,"Makefile","makefile","mk mak makefile","Makefile makefile GNUmakefile", "ifeq ifneq ifdef ifndef else endif define endef export unexport override private public static target-specific .PHONY .SUFFIXES .DEFAULT .PRECIOUS .INTERMEDIATE .SECONDARY .SECONDEXPANSION .DELETE_ON_ERROR .IGNORE .LOW_RESOLUTION_TIME .SILENT .EXPORT_ALL_VARIABLES .NOTPARALLEL .ONESHELL .POSIX",NULL,NULL,NULL,LINE_HASH,BLOCK_NONE,STR_DQ_SQ,FLAG_VARIABLES|FLAG_HYPHEN_IDENT,0,{0},0},
    {57,"CMake","cmake","cmake","CMakeLists.txt", "cmake_minimum_required project add_executable add_library target_link_libraries target_include_directories target_compile_options target_compile_definitions find_package find_library find_path find_program set unset option if elseif else endif foreach endforeach while endwhile function endfunction macro endmacro return break continue include install message configure_file file list string math",NULL,"ON OFF TRUE FALSE YES NO",NULL,LINE_HASH,{{"#[[","]]" }},STR_CMAKE,FLAG_VARIABLES,0,{0},0},
    {58,"Terraform","terraform","tf tfvars hcl","", "terraform provider resource data module variable output locals moved import check removed for_each count depends_on lifecycle provisioner connection backend required_providers required_version", "string number bool list map set object tuple any",NULL,NULL,{"#","//"},BLOCK_C,STR_DQ,FLAG_KEY_VALUE|FLAG_HYPHEN_IDENT,0,{0},0},
    {59,"PowerShell","powershell","ps1 psm1 psd1 ps1xml pssc cdxml","", "function param begin process end if elseif else switch foreach for while do until break continue return try catch finally throw trap data dynamicparam inlinescript parallel sequence workflow configuration class enum interface",NULL,"true false null",NULL,LINE_HASH,BLOCK_POWERSHELL,STR_DQ_SQ,FLAG_VARIABLES|FLAG_HYPHEN_IDENT,0,{0},0},
    {60,"Batch","batch","bat cmd","", "echo rem set setlocal endlocal if else for in do call goto exit pause shift choice errorlevel defined exist not equ neq lss leq gtr geq",NULL,NULL,NULL,{"REM ","rem ","::"},BLOCK_NONE,STR_DQ,FLAG_CASE_INSENSITIVE|FLAG_VARIABLES|FLAG_LINE_COMMENT_AT_START,0,{0},0},
    {61,"Fish","fish","fish","config.fish", KW_SHELL " function end if else switch case while for in begin return break continue and or not",NULL,NULL,NULL,LINE_HASH,BLOCK_NONE,STR_DQ_SQ,FLAG_VARIABLES,0,{0},0},
    {62,"Vimscript","vim","vim vimrc",".vimrc init.vim", "set let if elseif else endif for endfor while endwhile function endfunction return call execute source runtime autocmd augroup END command map nmap imap vmap xmap omap cmap nnoremap inoremap vnoremap xnoremap onoremap cnoremap highlight colorscheme syntax filetype plugin indent",NULL,NULL,NULL,{"\""},BLOCK_NONE,STR_DQ_SQ,FLAG_LINE_COMMENT_AT_START,0,{0},0},
    {63,"Assembly","assembly","asm s S nasm gas","", "section segment global extern public proc endp macro endm struct ends union record typedef equ textequ org align even db dw dd dq dt df dp dqword byte word dword qword ptr offset seg type length size sizeof mov push pop call ret jmp je jne jz jnz ja jb jae jbe jg jl jge jle loop int syscall",NULL,NULL,NULL,{";","#","//"},BLOCK_C,STR_DQ_SQ,FLAG_CASE_INSENSITIVE|FLAG_HYPHEN_IDENT,0,{0},0},
    {64,"GLSL","glsl","glsl vert frag geom tesc tese comp mesh task rgen rint rahit rchit rmiss rcall","", KW_C " layout location binding set uniform buffer shared coherent volatile restrict readonly writeonly attribute varying in out inout invariant precise smooth flat noperspective centroid sample patch", "void bool int uint float double vec2 vec3 vec4 ivec2 ivec3 ivec4 uvec2 uvec3 uvec4 bvec2 bvec3 bvec4 mat2 mat3 mat4 sampler2D sampler3D samplerCube texture2D image2D",NULL,NULL,LINE_C,BLOCK_C,STR_NONE,FLAG_PREPROCESSOR,0,{0},0},
    {65,"HLSL","hlsl","hlsl fx fxh cg cginc shader","", KW_C " cbuffer tbuffer register packoffset row_major column_major snorm unorm inout linear centroid nointerpolation noperspective sample groupshared", "void bool int uint float double half min10float min16float vector matrix float2 float3 float4 int2 int3 int4 uint2 uint3 uint4 bool2 bool3 bool4 Texture2D Texture3D TextureCube SamplerState Buffer RWBuffer StructuredBuffer RWStructuredBuffer",NULL,NULL,LINE_C,BLOCK_C,STR_DQ,FLAG_PREPROCESSOR|FLAG_ANNOTATIONS,0,{0},0},
    {66,"WGSL","wgsl","wgsl","", "alias break case const continue continuing default discard else enable false fn for if let loop override private read read_write return storage struct switch true type uniform var while workgroup", "bool i32 u32 f32 f16 vec2 vec3 vec4 mat2x2 mat2x3 mat2x4 mat3x2 mat3x3 mat3x4 mat4x2 mat4x3 mat4x4 array atomic texture_2d sampler",NULL,NULL,LINE_C,BLOCK_C,STR_NONE,FLAG_ANNOTATIONS,0,{0},0},
    {67,"CUDA","cuda","cu cuh","", KW_C " global device host shared constant managed restrict launch_bounds grid_constant cooperative_groups",TY_C " dim3 float2 float3 float4 int2 int3 int4 uint2 uint3 uint4 double2 double3 double4",NULL,NULL,LINE_C,BLOCK_C,STR_C,FLAG_PREPROCESSOR|FLAG_CHAR_LITERAL,0,{0},0},
    {68,"Verilog","verilog","v vh sv svh","", "module endmodule input output inout wire reg logic bit byte int integer longint shortint time real realtime event parameter localparam genvar generate endgenerate assign always always_ff always_comb always_latch initial final if else case casex casez endcase for foreach while repeat forever begin end fork join join_any join_none task endtask function endfunction return break continue typedef enum struct union packed signed unsigned const var static automatic",NULL,NULL,NULL,LINE_C,BLOCK_C,STR_DQ,FLAG_CASE_INSENSITIVE,0,{0},0},
    {69,"VHDL","vhdl","vhd vhdl","", "entity architecture component port generic map signal variable constant type subtype function procedure process begin end if then elsif else case when loop for while return exit next wait assert report severity library use package body configuration context generate record array range downto to is of in out inout buffer linkage", "bit bit_vector boolean character integer natural positive real string time std_logic std_logic_vector unsigned signed",NULL,NULL,LINE_DASH,BLOCK_C,STR_DQ_SQ,FLAG_CASE_INSENSITIVE|FLAG_CHAR_LITERAL,0,{0},0},
    {70,"Ada","ada","adb ads ada","", "abort abs abstract accept access aliased all and array at begin body case constant declare delay delta digits do else elsif end entry exception exit for function generic goto if in interface is limited loop mod new not null of or others out overriding package pragma private procedure protected raise range record rem renames requeue return reverse select separate some subtype synchronized tagged task terminate then type until use when while with xor", "Integer Natural Positive Float Boolean Character String Duration",NULL,NULL,LINE_DASH,BLOCK_NONE,STR_C,FLAG_CASE_INSENSITIVE|FLAG_CHAR_LITERAL,0,{0},0},
    {71,"Fortran","fortran","f for f77 f90 f95 f03 f08 f18","", "program module subroutine function end contains use implicit none integer real double precision complex logical character parameter dimension allocatable pointer target intent in out inout optional save data common equivalence external intrinsic call return if then else elseif endif do while enddo select case endselect where elsewhere endwhere allocate deallocate open close read write print format stop pause cycle exit",NULL,"true false",NULL,LINE_BANG,BLOCK_NONE,STR_DQ_SQ,FLAG_CASE_INSENSITIVE,0,{0},0},
    {72,"Pascal","pascal","pas lpr lfm","", "program unit interface implementation uses type var const procedure function begin end if then else case of for to downto do while repeat until with record object class interface property inherited nil true false div mod and or not xor shl shr in is as try except finally raise at on", "Integer Cardinal Int64 UInt64 Real Double Single Extended Boolean Char String AnsiString WideString UnicodeString Pointer TObject",NULL,NULL,LINE_C,{{"{","}"},{"(*","*)"}},STR_DQ_SQ,FLAG_CASE_INSENSITIVE|FLAG_NO_ESCAPE,0,{0},0},
    {73,"COBOL","cobol","cob cbl cpy","", "IDENTIFICATION DIVISION PROGRAM-ID ENVIRONMENT DATA PROCEDURE WORKING-STORAGE SECTION PERFORM IF ELSE END-IF EVALUATE WHEN OTHER MOVE COMPUTE ADD SUBTRACT MULTIPLY DIVIDE DISPLAY ACCEPT CALL RETURN STOP RUN PIC VALUE OCCURS REDEFINES FILE FD SELECT ASSIGN ORGANIZATION ACCESS RECORD KEY",NULL,NULL,NULL,{"*>","*"},BLOCK_NONE,STR_DQ_SQ,FLAG_CASE_INSENSITIVE|FLAG_HYPHEN_IDENT|FLAG_LINE_COMMENT_AT_START,0,{0},0},
    {74,"Visual Basic","vb","vb vbs bas cls frm","", "Dim As Integer Long Double Single Boolean String Object Variant Const Public Private Protected Friend Shared Static ReadOnly WriteOnly Property Get Set End If Then Else ElseIf Select Case For Each Next While Wend Do Loop Until Exit Return Function Sub Class Module Interface Enum Structure Namespace Imports Inherits Implements Overrides Overloads MustInherit NotInheritable Shadows WithEvents Handles RaiseEvent AddHandler RemoveHandler Try Catch Finally Throw Using SyncLock",NULL,"True False Nothing",NULL,{"'","REM ","rem "},BLOCK_NONE,STR_DQ,FLAG_CASE_INSENSITIVE|FLAG_LINE_COMMENT_AT_START,0,{0},0},
    {75,"Prolog","prolog","pl pro prolog","", "module use_module dynamic multifile discontiguous initialization meta_predicate predicate_property assert asserta assertz retract retractall clause call once repeat fail true false is mod rem div abs max min sqrt sin cos tan exp log random write read nl get_char put_char open close",NULL,"true false fail",NULL,LINE_PERCENT,BLOCK_C,STR_DQ_SQ,0,0,{0},0},
    {76,"Elm","elm","elm","elm.json", "module import as exposing type alias port if then else case of let in", "Int Float Bool Char String List Maybe Result Cmd Sub Program Html",NULL,NULL,LINE_DASH,BLOCK_HASKELL,{{"\"\"\"","\"\"\""},{"\"","\""},{"'","'"}},FLAG_CHAR_LITERAL,0,{0},0},
    {77,"Svelte","svelte","svelte","", KW_JS " script style template",TY_JS,NULL,NULL,LINE_C,BLOCK_HTML,STR_JS,FLAG_ANNOTATIONS,0,{0},0},
    {78,"Vue","vue","vue","", KW_JS " script style template defineProps defineEmits defineExpose withDefaults",TY_JS,NULL,NULL,LINE_C,BLOCK_HTML,STR_JS,FLAG_ANNOTATIONS,0,{0},0},
    {79,"Astro","astro","astro","", KW_JS " script style template",TY_JS,NULL,NULL,LINE_C,BLOCK_HTML,STR_JS,FLAG_ANNOTATIONS,0,{0},0},
    {80,"GraphQL","graphql","graphql gql","", "query mutation subscription fragment on type interface union enum input scalar schema extend directive implements repeatable", "Int Float String Boolean ID",NULL,NULL,LINE_HASH,BLOCK_NONE,{{"\"\"\"","\"\"\""},{"\"","\""}},FLAG_ANNOTATIONS,0,{0},0},
    {81,"Protobuf","protobuf","proto","", "syntax package import option message enum service rpc returns stream reserved extensions extend oneof map repeated optional required", "double float int32 int64 uint32 uint64 sint32 sint64 fixed32 fixed64 sfixed32 sfixed64 bool string bytes",NULL,NULL,LINE_C,BLOCK_C,STR_DQ_SQ,0,0,{0},0},
    {82,"Starlark","starlark","bzl star sky","BUILD WORKSPACE BUILD.bazel WORKSPACE.bazel MODULE.bazel", KW_PY " load provider rule attr struct depset",TY_PY,"True False None",NULL,LINE_HASH,BLOCK_NONE,STR_PY,0,0,{0},0},
    {83,"Meson","meson","meson","meson.build meson_options.txt", "project executable library static_library shared_library both_libraries jar test benchmark install_data install_subdir configure_file custom_target generator run_target subdir subproject dependency find_program get_option option if elif else endif foreach endforeach break continue and or not in",NULL,"true false",NULL,LINE_HASH,BLOCK_NONE,{{"'''","'''"},{"\"","\""},{"'","'"}},0,0,{0},0},
    {84,"Nginx","nginx","nginx conf","nginx.conf mime.types fastcgi_params proxy_params", "server location upstream listen server_name root index try_files rewrite return proxy_pass proxy_set_header fastcgi_pass fastcgi_param include access_log error_log ssl_certificate ssl_certificate_key gzip gzip_types client_max_body_size keepalive_timeout sendfile tcp_nopush tcp_nodelay types_hash_max_size",NULL,NULL,NULL,LINE_HASH,BLOCK_NONE,STR_DQ_SQ,FLAG_VARIABLES|FLAG_HYPHEN_IDENT,0,{0},0},
    {85,"Diff","diff","diff patch rej","",NULL,NULL,NULL,NULL,LINE_NONE,BLOCK_NONE,STR_NONE,FLAG_DIFF,0,{0},0},
    {86,"LaTeX","latex","tex sty cls ltx dtx ins","", "documentclass usepackage begin end section subsection subsubsection chapter part paragraph title author date maketitle tableofcontents label ref cite bibliography bibliographystyle include input includegraphics item textbf textit emph underline href url footnote caption centering",NULL,NULL,NULL,LINE_PERCENT,BLOCK_NONE,{{"$","$"}},0,0,{0},0},
    {87,"reStructuredText","restructuredtext","rst rest","",NULL,NULL,NULL,NULL,LINE_NONE,BLOCK_NONE,{{"``","``"}},FLAG_MARKDOWN|FLAG_DOC_RST,0,{0},0},
    {88,"CSV","csv","csv tsv psv","",NULL,NULL,NULL,NULL,LINE_NONE,BLOCK_NONE,STR_DQ,0,0,{0},0},
    {89,"JSONC","jsonc","jsonc","settings.json keybindings.json launch.json tasks.json",NULL,NULL,"true false null",NULL,LINE_C,BLOCK_C,STR_DQ,FLAG_JSON,0,{0},0},
    {90,"Haxe","haxe","hx hxsl","", KW_JAVA " typedef enum abstract macro dynamic inline override public private static function var final",NULL,NULL,NULL,LINE_C,BLOCK_C,STR_DQ_SQ,FLAG_ANNOTATIONS,0,{0},0},
    {91,"Hack","hack","hack hh hhi",".hhconfig", KW_PHP " shape dict vec keyset varray darray",NULL,NULL,NULL,{"//","#"},BLOCK_C,STR_PHP,FLAG_VARIABLES|FLAG_ANNOTATIONS,0,{0},0},
    {92,"Reason","reason","re rei","", "let module type exception external open include if else switch when try while for in to downto assert lazy", "int float bool char string unit list array option result ref",NULL,NULL,LINE_NONE,BLOCK_C,STR_C,FLAG_ANNOTATIONS|FLAG_PRIME_IDENT|FLAG_CHAR_LITERAL,0,{0},0},
    {93,"ReScript","rescript","res resi","rescript.json bsconfig.json", "let module type exception external open include if else switch when try while for in to downto assert lazy", "int float bool char string unit list array option result ref",NULL,NULL,LINE_C,BLOCK_C,STR_JS,FLAG_ANNOTATIONS|FLAG_PRIME_IDENT,0,{0},0},
    {94,"Pony","pony","pony","", "actor class trait interface primitive struct type new fun be let var if elseif else match while do repeat until for in try recover consume object lambda this true false and or not xor is isnt addressof compile_error compile_intrinsic digestof", "Bool String Array U8 U16 U32 U64 U128 USize I8 I16 I32 I64 I128 ISize F32 F64",NULL,NULL,LINE_C,BLOCK_C,STR_C,FLAG_ANNOTATIONS|FLAG_CHAR_LITERAL,0,{0},0},
    {95,"Chapel","chapel","chpl","", "module use import public private config param type proc iter operator class record union enum interface where throws try catch finally if then else select when otherwise for forall coforall in do while return break continue yield defer sync begin cobegin coforall on atomic ref const var",NULL,NULL,NULL,LINE_C,BLOCK_C,STR_DQ_SQ,FLAG_ANNOTATIONS,0,{0},0},
    {96,"Wolfram","wolfram","wl wls m nb cdf","", "Module Block With Function If Which Switch For While Do Table Map Apply Scan Select Cases ReplaceAll Rule RuleDelayed Set SetDelayed UpSet TagSet Condition Pattern Blank BlankSequence BlankNullSequence Alternatives",NULL,"True False Null Pi E I Infinity",NULL,LINE_NONE,BLOCK_OCAML,STR_DQ,0,0,{0},0},
    {97,"Awk","awk","awk gawk mawk nawk","", "BEGIN END BEGINFILE ENDFILE function return if else while do for in break continue next nextfile exit print printf getline delete split substr index length match sub gsub sprintf tolower toupper",NULL,NULL,NULL,LINE_HASH,BLOCK_NONE,STR_DQ,FLAG_VARIABLES,0,{0},0},
    {98,"jq","jq","jq","", "def as if then elif else end try catch reduce foreach import include modulemeta label break __loc__ and or not",NULL,"true false null",NULL,LINE_HASH,BLOCK_NONE,STR_DQ,FLAG_VARIABLES,0,{0},0},
    {99,"Move","move","move","Move.toml", "module script fun public entry native struct has copy drop store key acquires if else while loop break continue return let mut const use friend spec schema invariant aborts_if ensures modifies global", "bool u8 u16 u32 u64 u128 u256 address signer vector",NULL,NULL,LINE_C,BLOCK_C,STR_DQ,FLAG_ANNOTATIONS,0,{0},0},
    {100,"Apex","apex","cls trigger apex soql sosl","", KW_JAVA " trigger on before after insert update delete undelete with sharing without sharing inherited sharing global webservice testMethod",NULL,NULL,NULL,LINE_C,BLOCK_C,STR_DQ_SQ,FLAG_ANNOTATIONS,0,{0},0},
    {101,"ABAP","abap","abap","", "REPORT PROGRAM CLASS METHOD ENDMETHOD INTERFACE ENDINTERFACE DATA TYPES CONSTANTS PARAMETERS SELECT-OPTIONS IF ELSEIF ELSE ENDIF CASE WHEN ENDCASE DO ENDDO WHILE ENDWHILE LOOP ENDLOOP TRY CATCH ENDTRY RAISE MESSAGE WRITE FORMAT SKIP NEW-LINE",NULL,NULL,NULL,{"\"","*"},BLOCK_NONE,{{"'","'"},{"`","`"}},FLAG_CASE_INSENSITIVE|FLAG_HYPHEN_IDENT|FLAG_LINE_COMMENT_AT_START,0,{0},0},
    {102,"Smalltalk","smalltalk","st cs","", "self super nil true false thisContext",NULL,"nil true false",NULL,LINE_NONE,{{"\"","\""}},STR_DQ_SQ,0,0,{0},0},
    {103,"Forth","forth","fth forth 4th frt","", "IF ELSE THEN BEGIN UNTIL WHILE REPEAT DO LOOP +LOOP CASE OF ENDOF ENDCASE VARIABLE CONSTANT CREATE DOES ALLOT HERE CELLS CELL+ CHAR CHARS WORD FIND EXECUTE EVALUATE",NULL,NULL,NULL,{"\\"},{{"( ",")"}},{{".\"","\""},{"S\"","\""}},FLAG_CASE_INSENSITIVE,0,{0},0},
    {104,"Idris","idris","idr lidr","", "module import public export private abstract data record interface implementation namespace mutual total partial covering where let in case of if then else do pure", "Int Integer Double Bool Char String List Maybe Either IO Type",NULL,NULL,LINE_DASH,BLOCK_HASKELL,STR_C,FLAG_PRIME_IDENT|FLAG_CHAR_LITERAL,0,{0},0},
    {105,"Agda","agda","agda lagda","", "module import open public private abstract data record field constructor where let in case of if then else do postulate primitive mutual", "Set Type Bool Nat String Char Float",NULL,NULL,LINE_DASH,BLOCK_HASKELL,STR_C,FLAG_PRIME_IDENT|FLAG_CHAR_LITERAL,0,{0},0},
    {106,"Lean","lean","lean","lakefile.lean lean-toolchain", "theorem lemma def abbrev instance class structure inductive where let in if then else match with do return for while try catch finally throw import open namespace section variable universe axiom opaque noncomputable partial unsafe macro syntax elab", "Nat Int Float Bool Char String List Array Option Except IO Prop Type Sort",NULL,NULL,LINE_DASH,{{"/-","-/"}},STR_C,FLAG_ANNOTATIONS|FLAG_CHAR_LITERAL,0,{0},0},
    {107,"Coq","coq","v","_CoqProject", "Theorem Lemma Corollary Proposition Definition Fixpoint CoInductive Inductive Record Class Instance Proof Qed Defined Admitted Abort Section Module End Require Import Export Variable Variables Hypothesis Parameter Parameters Axiom Conjecture Context Let Ltac Notation Tactic",NULL,NULL,NULL,LINE_NONE,BLOCK_OCAML,STR_DQ,0,0,{0},0},
    {108,"PureScript","purescript","purs","spago.yaml spago.dhall", "module import as hiding data newtype type class instance derive foreign if then else case of let in where do ado", "Int Number Boolean Char String Array Maybe Either Effect",NULL,NULL,LINE_DASH,BLOCK_HASKELL,{{"\"\"\"","\"\"\""},{"\"","\""},{"'","'"}},FLAG_PRIME_IDENT|FLAG_CHAR_LITERAL,0,{0},0},
    {109,"SAS","sas","sas","", "data proc run quit set merge by if then else do end output retain length format informat label input cards datalines libname filename options title footnote ods",NULL,NULL,NULL,LINE_NONE,BLOCK_C,STR_DQ_SQ,FLAG_CASE_INSENSITIVE,0,{0},0},
    {110,"Stata","stata","do ado mata","", "program end syntax args if else while foreach forvalues quietly capture noisily regress summarize tabulate generate replace drop keep sort merge append use save clear set local global scalar matrix return ereturn",NULL,NULL,NULL,{"//","*"},BLOCK_C,STR_DQ_SQ,FLAG_VARIABLES|FLAG_LINE_COMMENT_AT_START,0,{0},0},
    {111,"systemd unit","systemd","service socket timer mount automount path target slice scope device nspawn link netdev network","", "Unit Service Install Socket Timer Mount Automount Path Target Slice Scope Device Description Documentation After Before Requires Wants Conflicts ExecStart ExecStop ExecReload Type Restart User Group WorkingDirectory Environment EnvironmentFile WantedBy RequiredBy Alias Also",NULL,"true false yes no on off",NULL,{"#",";"},BLOCK_NONE,STR_DQ_SQ,FLAG_KEY_VALUE|FLAG_HYPHEN_IDENT,0,{0},0},
    {112,"Git config","gitconfig","gitconfig gitmodules gitattributes gitignore",".gitconfig .gitmodules .gitattributes .gitignore .dockerignore .npmignore",NULL,NULL,"true false yes no on off",NULL,{"#",";"},BLOCK_NONE,STR_DQ_SQ,FLAG_KEY_VALUE|FLAG_HYPHEN_IDENT,0,{0},0},
    {113,"SSH config","sshconfig","sshconfig","config known_hosts authorized_keys", "Host Match HostName User Port IdentityFile ProxyJump ProxyCommand ForwardAgent ForwardX11 LocalForward RemoteForward DynamicForward StrictHostKeyChecking UserKnownHostsFile GlobalKnownHostsFile ServerAliveInterval ServerAliveCountMax TCPKeepAlive Compression PreferredAuthentications PubkeyAuthentication PasswordAuthentication ChallengeResponseAuthentication",NULL,"yes no true false",NULL,LINE_HASH,BLOCK_NONE,STR_DQ_SQ,FLAG_KEY_VALUE|FLAG_HYPHEN_IDENT|FLAG_CASE_INSENSITIVE,0,{0},0},
    {114,"Properties","properties","properties props env dotenv",".env .env.local .env.example .env.development .env.production", "export",NULL,"true false yes no on off",NULL,{"#","!"},BLOCK_NONE,STR_DQ_SQ,FLAG_KEY_VALUE|FLAG_HYPHEN_IDENT|FLAG_VARIABLES,0,{0},0},
    {115,"Handlebars","handlebars","hbs handlebars mustache","", KW_JS,TY_JS,NULL,NULL,LINE_NONE,{{"{{!--","--}}"}},STR_JS,FLAG_ANNOTATIONS,0,{0},0},
    {116,"Twig","twig","twig","", "extends block endblock include embed use macro endmacro import from as if elseif else endif for endfor set endset filter endfilter apply endapply verbatim endverbatim spaceless endspaceless autoescape endautoescape sandbox with only ignore missing",NULL,"true false null",NULL,LINE_NONE,{{"{#","#}"}},STR_DQ_SQ,0,0,{0},0},
    {117,"Jinja","jinja","jinja jinja2 j2","", KW_PY " extends block endblock include import from as macro endmacro call endcall filter endfilter with endwith autoescape endautoescape raw endraw",TY_PY,"True False None",NULL,LINE_NONE,{{"{#","#}"}},STR_PY,0,0,{0},0},
    {118,"ERB","erb","erb rhtml","", KW_RUBY,NULL,"true false nil",NULL,LINE_HASH,{{"<%#","%>"},{"<!--","-->"}},STR_RUBY,FLAG_VARIABLES|FLAG_ANNOTATIONS,0,{0},0},
    {119,"Razor","razor","cshtml razor","", KW_JAVA " model using inject section functions page layout",NULL,NULL,NULL,LINE_C,{{"@*","*@"},{"<!--","-->"}},STR_DQ_SQ,FLAG_ANNOTATIONS|FLAG_VARIABLES,0,{0},0},
    {120,"JSP","jsp","jsp jspf tag","", KW_JAVA,NULL,NULL,NULL,LINE_C,{{"<%--","--%>"},{"<!--","-->"}},STR_DQ_SQ,FLAG_ANNOTATIONS,0,{0},0},
    {121,"ColdFusion","coldfusion","cfm cfc cfml","Application.cfc", KW_JS,NULL,NULL,NULL,LINE_C,{{"<!---","--->"}},STR_DQ_SQ,FLAG_MARKUP,0,{0},0},
    {122,"ActionScript","actionscript","as","", KW_JS " package internal dynamic final override native",TY_JS,NULL,NULL,LINE_C,BLOCK_C,STR_DQ_SQ,FLAG_ANNOTATIONS,0,{0},0},
    {123,"CoffeeScript","coffeescript","coffee litcoffee iced","Cakefile", KW_JS " then unless until loop of by when",TY_JS,"true false null undefined yes no on off",NULL,LINE_HASH,{{"###","###"}},{{"\"\"\"","\"\"\""},{"'''","'''"},{"\"","\""},{"'","'"}},FLAG_ANNOTATIONS|FLAG_VARIABLES,0,{0},0},
    {124,"LiveScript","livescript","ls","", KW_JS " then unless until loop of by when",TY_JS,"true false null undefined yes no on off",NULL,LINE_HASH,{{"/*","*/"}},{{"\"\"\"","\"\"\""},{"'''","'''"},{"\"","\""},{"'","'"}},FLAG_ANNOTATIONS|FLAG_VARIABLES,0,{0},0},
    {125,"Delphi","delphi","dpr dpk pas inc dfm fmx","", "program unit interface implementation uses type var const procedure function begin end if then else case of for to downto do while repeat until with record object class interface property inherited nil true false div mod and or not xor shl shr in is as try except finally raise at on constructor destructor published private protected public strict sealed abstract virtual override overload reintroduce message dispid implements contains requires package library exports", "Integer Cardinal Int64 UInt64 Real Double Single Extended Boolean Char String AnsiString WideString UnicodeString Pointer TObject",NULL,NULL,LINE_C,{{"{","}"},{"(*","*)"}},STR_DQ_SQ,FLAG_CASE_INSENSITIVE|FLAG_NO_ESCAPE,0,{0},0},
    {126,"Objective-C++","objective-cpp","mm","", KW_C " class namespace public private protected virtual friend template typename new delete this operator try catch throw using interface implementation protocol end property synthesize dynamic selector encode synchronized autoreleasepool",TY_C " NSString NSInteger NSUInteger CGFloat BOOL id SEL Class string vector map",NULL,NULL,LINE_C,BLOCK_C,STR_C,FLAG_PREPROCESSOR|FLAG_ANNOTATIONS|FLAG_CHAR_LITERAL,0,{0},0},
    {127,"Metal","metal","metal","", KW_C " kernel vertex fragment compute device threadgroup constant thread threadgroup_imageblock",TY_C " float2 float3 float4 half2 half3 half4 int2 int3 int4 uint2 uint3 uint4 bool2 bool3 bool4 texture2d sampler",NULL,NULL,LINE_C,BLOCK_C,STR_C,FLAG_PREPROCESSOR|FLAG_ANNOTATIONS|FLAG_CHAR_LITERAL,0,{0},0},
    {128,"OpenCL","opencl","cl opencl","", KW_C " kernel global local constant private generic read_only write_only read_write",TY_C " float2 float3 float4 int2 int3 int4 uint2 uint3 uint4 image2d_t sampler_t event_t",NULL,NULL,LINE_C,BLOCK_C,STR_C,FLAG_PREPROCESSOR|FLAG_CHAR_LITERAL,0,{0},0},
    {129,"Slang","slang","slang","", KW_C " cbuffer tbuffer register packoffset row_major column_major snorm unorm inout linear centroid nointerpolation noperspective sample groupshared", "void bool int uint float double half vector matrix float2 float3 float4 int2 int3 int4 uint2 uint3 uint4 Texture2D Texture3D TextureCube SamplerState Buffer RWBuffer StructuredBuffer",NULL,NULL,LINE_C,BLOCK_C,STR_DQ,FLAG_PREPROCESSOR|FLAG_ANNOTATIONS,0,{0},0},
    {130,"Cairo","cairo","cairo","Scarb.toml", KW_RUST " contract interface component storage event constructor external view",TY_RUST,"true false",NULL,LINE_C,BLOCK_C,STR_DQ,FLAG_ANNOTATIONS,0,{0},0},
    {131,"Cadence","cadence","cdc","", "access all pub priv contract struct resource interface event enum fun let var if else while for in return break continue switch case default pre post prepare execute destroy create import from", "Int UInt Int8 Int16 Int32 Int64 Int128 Int256 UInt8 UInt16 UInt32 UInt64 UInt128 UInt256 Fix64 UFix64 Bool String Character Address PublicAccount AuthAccount",NULL,NULL,LINE_C,BLOCK_C,STR_DQ,FLAG_ANNOTATIONS,0,{0},0},
    {132,"Circom","circom","circom","", "template component signal input output var function if else for while return assert log include pragma circom custom_templates",NULL,NULL,NULL,LINE_C,BLOCK_C,STR_DQ,0,0,{0},0},
    {133,"Noir","noir","nr","Nargo.toml", KW_RUST " unconstrained comptime global",TY_RUST,"true false",NULL,LINE_C,BLOCK_C,STR_DQ,FLAG_ANNOTATIONS,0,{0},0},
    {134,"Bicep","bicep","bicep","", "targetScope resource module param var output type func import as existing if for in", "string int bool object array secureString secureObject",NULL,NULL,LINE_C,BLOCK_C,STR_DQ_SQ,FLAG_ANNOTATIONS,0,{0},0},
    {135,"Pulumi","pulumi","yaml","Pulumi.yaml",KW_YAML,NULL,"true false null",NULL,LINE_HASH,BLOCK_NONE,STR_DQ_SQ,FLAG_KEY_VALUE|FLAG_HYPHEN_IDENT,0,{0},0},
    {136,"Rego","rego","rego","", "package import default else some every in with as not",NULL,"true false null",NULL,LINE_HASH,BLOCK_NONE,{{"`","`"},{"\"","\""}},FLAG_NO_ESCAPE_BACKTICK,0,{0},0},
    {137,"Cue","cue","cue","", "package import for in if let", "bool string bytes int float number null",NULL,NULL,LINE_C,BLOCK_NONE,{{"\"\"\"","\"\"\""},{"\"","\""}},FLAG_ANNOTATIONS,0,{0},0},
    {138,"Jsonnet","jsonnet","jsonnet libsonnet","", "local function if then else for in import importstr importbin error assert tailstrict",NULL,"true false null self super",NULL,{"//","#"},BLOCK_C,{{"|||","|||"},{"\"","\""},{"'","'"}},0,0,{0},0},
    {139,"Dhcpd","dhcpd","conf","dhcpd.conf", "subnet netmask range option host group shared-network pool class subclass failover peer primary secondary authoritative not authoritative default-lease-time max-lease-time fixed-address hardware ethernet filename next-server",NULL,NULL,NULL,LINE_HASH,BLOCK_C,STR_DQ,FLAG_HYPHEN_IDENT,0,{0},0},
    {140,"Apache","apache","conf htaccess",".htaccess httpd.conf apache2.conf", "ServerName ServerAlias DocumentRoot Directory DirectoryIndex Options AllowOverride Require Order Allow Deny RewriteEngine RewriteRule RewriteCond ProxyPass ProxyPassReverse VirtualHost Listen LoadModule Include IncludeOptional ErrorLog CustomLog LogLevel SSLEngine SSLCertificateFile SSLCertificateKeyFile",NULL,NULL,NULL,LINE_HASH,BLOCK_NONE,STR_DQ_SQ,FLAG_VARIABLES|FLAG_HYPHEN_IDENT,0,{0},0},
    {141,"Gleam","gleam","gleam","gleam.toml","as assert auto case const delegate derive echo else fn if implement import let macro opaque panic pub test todo type use","Int Float String Bool List Result Option Nil BitArray Dict","True False Nil Ok Error",NULL,LINE_C,BLOCK_NONE,STR_DQ,0,0,{0},0},
    {142,"Mojo","mojo","mojo \xf0\x9f\x94\xa5","",KW_PY " fn var let struct trait alias owned borrowed inout raises capturing comptime ref mut out",TY_PY " Int Int8 Int16 Int32 Int64 UInt8 UInt16 UInt32 UInt64 Float16 Float32 Float64 Bool String SIMD DType List Dict Tensor","True False None",NULL,LINE_HASH,BLOCK_NONE,STR_PY,FLAG_ANNOTATIONS,0,{0},0},
    {143,"Hare","hare","ha","","abort alloc append as assert break case const continue def defer delete else enum export fn for free if is insert len let match nullable offset return size static switch type union use vaarg vaend vastart yield","bool done f32 f64 i8 i16 i32 i64 int never null opaque rune size str u8 u16 u32 u64 uint uintptr valist void","true false null",NULL,LINE_C,BLOCK_NONE,STR_JS,FLAG_ANNOTATIONS|FLAG_CHAR_LITERAL,0,{0},0},
    {144,"Janet","janet","janet jdn","project.janet","def defn defn- defmacro defmacro- var fn do if when unless cond case match let loop each for while break set quote quasiquote unquote splice try error import use",NULL,"true false nil",NULL,LINE_HASH,BLOCK_NONE,{{"``","``"},{"\"","\""}},FLAG_HYPHEN_IDENT,0,{0},0},
    {145,"Fennel","fennel","fnl","","fn lambda let local var set global macro macros if when do while for each icollect collect accumulate faccumulate match case import-macros require include values doto",NULL,"true false nil",NULL,LINE_SEMI,BLOCK_NONE,STR_DQ,FLAG_HYPHEN_IDENT,0,{0},0},
    {146,"Racket","racket","rkt rktl rktd scrbl","info.rkt","define define-values define-syntax define-syntax-rule lambda let let* letrec let-values if cond case when unless begin set! quote quasiquote unquote require provide module module+ struct match for for/list for/fold for/vector parameterize with-handlers raise",NULL,"#t #f #true #false null empty",NULL,LINE_SEMI,BLOCK_LISP,STR_DQ,FLAG_HYPHEN_IDENT,0,{0},0},
    {147,"Raku","raku","raku rakumod rakutest rakudoc p6 pm6 pl6 nqp","META6.json","my our has state constant sub method submethod multi proto only class role grammar module package unit token rule regex use need import require if elsif else unless with orwith without for loop while until repeat given when default return take gather do try CATCH CONTROL die fail last next redo is does but and or not","Int Num Rat Str Bool Array Hash List Seq Map Set Bag Any Mu Cool Block Code","True False Nil Empty",NULL,LINE_HASH,BLOCK_NONE,STR_DQ_SQ,FLAG_VARIABLES|FLAG_HYPHEN_IDENT,0,{0},0},
    {148,"Vala","vala","vala vapi","","abstract as async base break case catch class const construct continue default delegate delete do dynamic else enum errordomain extern false finally for foreach get if in inline interface internal is lock namespace new null out override owned private protected public ref return set signal sizeof static struct switch this throw throws true try typeof unowned using var virtual void weak while yield","bool char uchar int uint short ushort long ulong int8 int16 int32 int64 uint8 uint16 uint32 uint64 float double string unichar size_t ssize_t",NULL,NULL,LINE_C,BLOCK_C,{{"\"\"\"","\"\"\""},{"\"","\""},{"'","'"}},FLAG_ANNOTATIONS|FLAG_CHAR_LITERAL|FLAG_PREPROCESSOR,0,{0},0},
    {149,"Ballerina","ballerina","bal","Ballerina.toml","import public private function returns return if else foreach while do break continue match type record object service resource remote isolated transactional final const var check checkpanic trap fail error panic worker fork wait lock transaction retry rollback commit from where select let on equals join limit order by ascending descending","int float decimal string boolean byte json xml map table stream future handle any anydata never readonly","true false null",NULL,LINE_C,BLOCK_NONE,{{"`","`"},{"\"","\""}},FLAG_ANNOTATIONS,0,{0},0},
    {150,"Roc","roc","roc","","app platform package module interface exposes imports provides requires packages generates if then else when is as expect dbg crash import exposing","Str Num I8 I16 I32 I64 I128 U8 U16 U32 U64 U128 F32 F64 Dec Bool List Dict Set Result Task",NULL,NULL,LINE_HASH,BLOCK_NONE,{{"\"\"\"","\"\"\""},{"\"","\""},{"'","'"}},FLAG_CHAR_LITERAL,0,{0},0},
    {151,"Koka","koka","kk","","fun fn val var effect handler handle with match if then elif else return import module pub abstract struct type alias interface ctl final raw mask override named scoped linear rec co con inline noinline extern","int float64 bool char string list maybe either exn div ndet io total pure console","True False Nothing Just",NULL,LINE_C,BLOCK_C,STR_C,FLAG_CHAR_LITERAL|FLAG_PRIME_IDENT,0,{0},0},
    {152,"Unison","unison","u","","ability structural unique type use namespace match with cases if then else let handle where do","Nat Int Float Boolean Text Char Bytes List Optional Request","true false",NULL,LINE_DASH,BLOCK_HASKELL,STR_DQ,FLAG_PRIME_IDENT,0,{0},0},
    {153,"Hy","hy","hy","","defn defmacro defclass fn setv let if when unless cond do for while break continue import require try except finally raise return yield with quote quasiquote unquote and or not in is",NULL,"True False None",NULL,LINE_SEMI,BLOCK_NONE,STR_DQ,FLAG_HYPHEN_IDENT,0,{0},0},
    {154,"Q#","qsharp","qs","qsharp.json","namespace open operation function body adjoint controlled auto distribute invert intrinsic let set mutable use borrow within apply if elif else for while repeat until fixup return fail is new newtype import export","Unit Int BigInt Double Bool String Qubit Result Pauli Range","true false One Zero PauliI PauliX PauliY PauliZ",NULL,LINE_C,BLOCK_NONE,STR_DQ,FLAG_ANNOTATIONS,0,{0},0},
    {155,"Kusto (KQL)","kusto","kql csl kusto","","let where project project-away project-rename extend summarize by count distinct take top limit sort order asc desc join kind on union render as parse evaluate mv-expand make-series range invoke between in has contains startswith endswith and or not datatable materialize","bool datetime dynamic guid int long real string timespan decimal","true false null",NULL,LINE_C,BLOCK_NONE,STR_DQ_SQ,FLAG_CASE_INSENSITIVE|FLAG_HYPHEN_IDENT,0,{0},0},
    {156,"PromQL","promql","promql","","by without on ignoring group_left group_right offset bool and or unless sum min max avg group stddev stdvar count count_values bottomk topk quantile rate irate increase delta idelta deriv histogram_quantile label_replace label_join absent time vector scalar",NULL,NULL,NULL,LINE_HASH,BLOCK_NONE,STR_JS,0,0,{0},0},
    {157,"AutoHotkey","autohotkey","ahk ahkl","","if else loop while until for in break continue return goto gosub try catch finally throw global local static class extends new Send SendInput Sleep MsgBox Run WinActivate WinWait IfWinActive Hotkey SetTimer Gui",NULL,"true false",NULL,{";"},BLOCK_C,STR_DQ,FLAG_CASE_INSENSITIVE|FLAG_VARIABLES,0,{0},0},
    {158,"AppleScript","applescript","applescript scpt","","tell end on to if then else repeat while until with times from by return set get copy of in is not and or contains try error considering ignoring script property global local my me it",NULL,"true false missing value",NULL,{"--","#"},BLOCK_OCAML,STR_DQ,FLAG_CASE_INSENSITIVE,0,{0},0},
    {159,"Gherkin","gherkin","feature","","Feature Background Scenario Outline Examples Given When Then And But Rule Example Scenarios Template Ability Business Need",NULL,NULL,NULL,LINE_HASH,BLOCK_NONE,{{"\"\"\"","\"\"\""},{"\"","\""}},FLAG_ANNOTATIONS,0,{0},0},
    {160,"Thrift","thrift","thrift","","namespace include cpp_include typedef enum struct union exception service extends oneway throws required optional const senum","bool byte i8 i16 i32 i64 double string binary list set map void",NULL,NULL,{"//","#"},BLOCK_C,STR_DQ_SQ,0,0,{0},0},
    {161,"Cap'n Proto","capnp","capnp","","struct union enum interface group annotation const using import extends namespace","Void Bool Int8 Int16 Int32 Int64 UInt8 UInt16 UInt32 UInt64 Float32 Float64 Text Data List AnyPointer","true false void",NULL,LINE_HASH,BLOCK_NONE,STR_DQ,FLAG_ANNOTATIONS,0,{0},0},
    {162,"FlatBuffers","flatbuffers","fbs","","namespace include attribute table struct enum union root_type file_identifier file_extension rpc_service","bool byte ubyte short ushort int uint long ulong float double int8 uint8 int16 uint16 int32 uint32 int64 uint64 float32 float64 string",NULL,NULL,LINE_C,BLOCK_C,STR_DQ,0,0,{0},0},
    {163,"Smithy","smithy","smithy","smithy-build.json","namespace use metadata service operation resource structure union list map set string blob boolean byte short integer long float double bigInteger bigDecimal timestamp document enum intEnum apply with for input output errors",NULL,"true false null",NULL,LINE_C,BLOCK_NONE,{{"\"\"\"","\"\"\""},{"\"","\""}},FLAG_ANNOTATIONS,0,{0},0},
    {164,"Puppet","puppet","pp epp","Puppetfile","class define node include require contain inherits if elsif else unless case default and or in function type plan apply attr private resource notify subscribe before ensure present absent file package service exec user group",NULL,"true false undef",NULL,LINE_HASH,BLOCK_C,STR_DQ_SQ,FLAG_VARIABLES|FLAG_HYPHEN_IDENT,0,{0},0},
    {165,"Just","just","just","justfile Justfile .justfile","alias export import mod set if else unset",NULL,"true false",NULL,LINE_HASH,BLOCK_NONE,{{"'''","'''"},{"\"\"\"","\"\"\""},{"\"","\""},{"'","'"}},FLAG_VARIABLES|FLAG_HYPHEN_IDENT,0,{0},0},
    {166,"Ninja","ninja","ninja","build.ninja","rule build default pool subninja include command depfile deps description generator restat rspfile rspfile_content",NULL,NULL,NULL,LINE_HASH,BLOCK_NONE,STR_NONE,FLAG_VARIABLES|FLAG_HYPHEN_IDENT,0,{0},0},
    {167,"Kconfig","kconfig","kconfig","Kconfig Config.in","config menuconfig choice endchoice comment menu endmenu if endif source mainmenu bool tristate string hex int default depends on select imply visible range help prompt option modules",NULL,"y n m",NULL,LINE_HASH,BLOCK_NONE,STR_DQ_SQ,FLAG_HYPHEN_IDENT,0,{0},0},
    {168,"Device Tree","devicetree","dts dtsi dtso overlay","","compatible reg status interrupts interrupt-parent clocks clock-names pinctrl-names pinctrl-0 gpios label model chosen aliases memory cpus",NULL,"okay disabled",NULL,LINE_C,BLOCK_C,STR_DQ,FLAG_PREPROCESSOR|FLAG_HYPHEN_IDENT,0,{0},0},
    {169,"Linker Script","linkerscript","ld lds","","ENTRY SECTIONS MEMORY OUTPUT_FORMAT OUTPUT_ARCH INCLUDE INPUT GROUP PROVIDE PROVIDE_HIDDEN KEEP ALIGN SIZEOF ADDR LOADADDR ORIGIN LENGTH ASSERT DISCARD AT",NULL,NULL,NULL,LINE_NONE,BLOCK_C,STR_DQ,0,0,{0},0},
    {170,"LLVM IR","llvm","ll","","define declare global constant private internal external linkonce weak common appending dllimport dllexport hidden protected default unnamed_addr align alloca load store getelementptr call ret br switch phi select icmp fcmp add sub mul sdiv udiv srem urem fadd fsub fmul fdiv and or xor shl lshr ashr trunc zext sext fptrunc fpext bitcast inttoptr ptrtoint to label type attributes metadata nsw nuw inbounds tail","void i1 i8 i16 i32 i64 i128 half float double ptr label metadata",NULL,NULL,{";"},BLOCK_NONE,STR_DQ,FLAG_VARIABLES,0,{0},0},
    {171,"WebAssembly Text","wat","wat wast","","module func param result local global table memory elem data start type import export call call_indirect return if then else end block loop br br_if br_table drop select unreachable nop mut offset","i32 i64 f32 f64 v128 funcref externref anyfunc",NULL,NULL,{";;"},{{"(;",";)"}},STR_DQ,FLAG_VARIABLES|FLAG_HYPHEN_IDENT,0,{0},0},
    {172,"Pkl","pkl","pkl","PklProject","amends import extends module open abstract local hidden fixed const typealias class function let when is as new for in if else throw trace read output","Any Boolean Int Float Number String Duration DataSize List Set Map Listing Mapping Dynamic Typed Null","true false null",NULL,LINE_C,BLOCK_C,{{"\"\"\"","\"\"\""},{"\"","\""}},FLAG_ANNOTATIONS,0,{0},0},
    {173,"KDL","kdl","kdl","",NULL,NULL,"#true #false #null true false null",NULL,LINE_C,BLOCK_C,{{"r#\"","\"#"},{"\"","\""}},FLAG_HYPHEN_IDENT,0,{0},0},
    {174,"HJSON","hjson","hjson","",NULL,NULL,"true false null",NULL,{"#","//"},BLOCK_C,{{"'''","'''"},{"\"","\""},{"'","'"}},FLAG_KEY_VALUE,0,{0},0},
    {175,"RON","ron","ron","",NULL,NULL,"true false Some None",NULL,LINE_C,BLOCK_C,STR_RUST,FLAG_CHAR_LITERAL,0,{0},0},
    {176,"Dhall","dhall","dhall","","let in if then else as using merge missing with forall toMap showConstructor assert","Bool Natural Integer Double Text List Optional Type Kind Sort","True False None Some",NULL,LINE_DASH,BLOCK_HASKELL,{{"''","''"},{"\"","\""}},FLAG_HYPHEN_IDENT,0,{0},0},
    {177,"Typst","typst","typ typst","",NULL,NULL,NULL,NULL,LINE_C,BLOCK_C,STR_DQ,FLAG_MARKDOWN|FLAG_DOC_EQ_HEADINGS|FLAG_DOC_HASH_FUNCS,0,{0},0},
    {178,"AsciiDoc","asciidoc","adoc asciidoc asc","",NULL,NULL,NULL,NULL,LINE_C,BLOCK_NONE,STR_NONE,FLAG_MARKDOWN|FLAG_DOC_EQ_HEADINGS|FLAG_LINE_COMMENT_AT_START,0,{0},0},
    {179,"Org","org","org","",NULL,NULL,NULL,NULL,{"# "},BLOCK_NONE,STR_NONE,FLAG_MARKDOWN|FLAG_DOC_STAR_HEADINGS|FLAG_DOC_ORG,0,{0},0},
    {180,"Textile","textile","textile","",NULL,NULL,NULL,NULL,LINE_NONE,BLOCK_NONE,STR_NONE,FLAG_MARKDOWN|FLAG_DOC_TEXTILE,0,{0},0},
    {181,"Perl POD","pod","pod","",NULL,NULL,NULL,NULL,LINE_NONE,BLOCK_NONE,STR_NONE,FLAG_MARKDOWN,0,{0},0},
    {182,"Roff (man)","roff","roff troff man mdoc ms me 1 2 3 4 5 6 7 8 9","",NULL,NULL,NULL,NULL,{".\\\"","'\\\""},BLOCK_NONE,STR_NONE,FLAG_MARKDOWN|FLAG_LINE_COMMENT_AT_START,0,{0},0},
    {183,"Texinfo","texinfo","texi texinfo txi","","node chapter section subsection subsubsection unnumbered appendix top menu end example lisp smallexample display quotation itemize enumerate table item code var samp file kbd key emph strong ref xref pxref uref url cindex findex vindex include setfilename settitle copying titlepage bye",NULL,NULL,NULL,{"@c ","@comment "},BLOCK_NONE,STR_NONE,FLAG_LINE_COMMENT_AT_START,0,{0},0},
    {184,"BibTeX","bibtex","bib bibtex","","article book booklet conference inbook incollection inproceedings manual mastersthesis misc phdthesis proceedings techreport unpublished online string preamble comment",NULL,NULL,NULL,LINE_PERCENT,BLOCK_NONE,{{"{","}"},{"\"","\""}},FLAG_CASE_INSENSITIVE|FLAG_KEY_VALUE,0,{0},0},
    {185,"Mermaid","mermaid","mmd mermaid","","graph flowchart sequenceDiagram classDiagram stateDiagram stateDiagram-v2 erDiagram journey gantt pie quadrantChart requirementDiagram gitGraph mindmap timeline sankey-beta xychart-beta block-beta subgraph end participant actor loop alt else opt par and rect note over left right of as title section direction TB TD BT RL LR class click style linkStyle classDef",NULL,NULL,NULL,{"%%"},BLOCK_NONE,STR_DQ,FLAG_HYPHEN_IDENT,0,{0},0},
    {186,"PlantUML","plantuml","puml plantuml iuml pu","","startuml enduml startmindmap endmindmap startgantt endgantt actor participant boundary control entity database collections queue usecase class interface abstract enum annotation package namespace node folder frame cloud component artifact rectangle note end as of on left right top bottom over alt else opt loop par break critical group ref activate deactivate destroy return skinparam title header footer legend",NULL,NULL,NULL,{"'"},{{"/'","'/"}},STR_DQ,FLAG_ANNOTATIONS|FLAG_HYPHEN_IDENT,0,{0},0},
    {187,"Graphviz (DOT)","dot","dot gv","","graph digraph subgraph node edge strict label shape color style rankdir rank fontname fontsize fillcolor penwidth arrowhead arrowtail dir splines",NULL,NULL,NULL,{"//","#"},BLOCK_C,STR_DQ,FLAG_CASE_INSENSITIVE,0,{0},0},
    {188,"HTTP","http","http rest","","GET POST PUT PATCH DELETE HEAD OPTIONS CONNECT TRACE HTTP",NULL,NULL,NULL,{"#","//"},BLOCK_NONE,STR_DQ,FLAG_KEY_VALUE|FLAG_HYPHEN_IDENT|FLAG_VARIABLES,0,{0},0},
    {189,"Pug","pug","pug jade","",KW_MARKUP_TAGS " include extends block append prepend mixin if else unless case when default each while",NULL,"true false null",NULL,LINE_C,BLOCK_NONE,STR_JS,FLAG_HYPHEN_IDENT|FLAG_VARIABLES,0,{0},0},
    {190,"Haml","haml","haml","",KW_MARKUP_TAGS,NULL,"true false nil",NULL,{"-#","/"},BLOCK_NONE,STR_RUBY,FLAG_HYPHEN_IDENT|FLAG_VARIABLES|FLAG_LINE_COMMENT_AT_START,0,{0},0},
    {191,"Slim","slim","slim","",KW_MARKUP_TAGS " doctype",NULL,"true false nil",NULL,{"/"},BLOCK_NONE,STR_RUBY,FLAG_HYPHEN_IDENT|FLAG_VARIABLES|FLAG_LINE_COMMENT_AT_START,0,{0},0},
    {192,"Liquid","liquid","liquid","","if elsif else endif unless endunless case when endcase for endfor in break continue cycle tablerow endtablerow assign capture endcapture increment decrement include render section layout raw endraw comment endcomment liquid echo with as",NULL,"true false nil empty blank",NULL,LINE_NONE,{{"{% comment %}","{% endcomment %}"},{"<!--","-->"}},STR_DQ_SQ,0,0,{0},0},
    {193,"Nunjucks","nunjucks","njk nunjucks","","if elif else endif for in endfor set endset block endblock extends include import from as macro endmacro call endcall filter endfilter raw endraw",NULL,"true false none null",NULL,LINE_NONE,{{"{#","#}"}},STR_DQ_SQ,0,0,{0},0},
    {194,"Blade","blade","blade.php","",KW_PHP " extends section endsection yield include if elseif else endif foreach endforeach for endfor while endwhile unless endunless isset empty auth guest csrf method component endcomponent slot endslot stack push endpush props",NULL,"true false null",NULL,LINE_NONE,{{"{{--","--}}"},{"<!--","-->"}},STR_PHP,FLAG_VARIABLES|FLAG_ANNOTATIONS,0,{0},0},
    {195,"EJS","ejs","ejs","",KW_JS,TY_JS,"true false null undefined",NULL,LINE_C,{{"<%#","%>"},{"<!--","-->"}},STR_JS,FLAG_ANNOTATIONS,0,{0},0},
    {196,"templ","templ","templ","",KW_GO " templ css script",TY_GO,"true false nil",NULL,LINE_C,BLOCK_C,STR_GO,FLAG_ANNOTATIONS|FLAG_NO_ESCAPE_BACKTICK,0,{0},0},
    {197,"Nushell","nushell","nu","config.nu env.nu","def def-env export extern module use let let-env mut const if else match for in loop while break continue return try catch alias source overlay hide where each select get length sort-by group-by","int float string bool date duration filesize list record table closure nothing any binary","true false null",NULL,LINE_HASH,BLOCK_NONE,{{"`","`"},{"\"","\""},{"'","'"}},FLAG_VARIABLES|FLAG_HYPHEN_IDENT,0,{0},0},
    {198,"Elvish","elvish","elv","rc.elv","var set del fn if elif else while for try catch finally break continue return use and or coalesce pragma",NULL,"$true $false $nil",NULL,LINE_HASH,BLOCK_NONE,STR_DQ_SQ,FLAG_VARIABLES|FLAG_HYPHEN_IDENT,0,{0},0},
    {199,"C Shell","csh","csh tcsh",".cshrc .tcshrc .login .logout","if then else endif foreach end while switch case breaksw endsw default goto set setenv unset unsetenv alias source exit shift echo",NULL,NULL,NULL,LINE_HASH,BLOCK_NONE,STR_DQ_SQ,FLAG_VARIABLES,0,{0},0},
    {200,"Luau","luau","luau","",KW_LUA " continue export type typeof","number string boolean nil any never unknown thread buffer","true false nil",NULL,LINE_DASH,BLOCK_LUA,{{"`","`"},{"[[","]]"},{"\"","\""},{"'","'"}},0,0,{0},0},
    {201,"MoonScript","moonscript","moon","","class extends with using import export from local if then else elseif unless switch when for in while do return break continue and or not super self",NULL,"true false nil",NULL,LINE_DASH,BLOCK_NONE,STR_LUA,FLAG_VARIABLES,0,{0},0},
    {202,"Teal","teal","tl","tlconfig.lua",KW_LUA " record enum interface global type is as where","number integer string boolean nil any thread","true false nil",NULL,LINE_DASH,BLOCK_LUA,STR_LUA,0,0,{0},0},
    {203,"Wren","wren","wren","","as break class construct continue else false for foreign if import in is null return static super this true var while","Fiber Fn List Map Num Object Range Sequence String System","true false null",NULL,LINE_C,BLOCK_C,{{"\"\"\"","\"\"\""},{"\"","\""}},FLAG_VARIABLES,0,{0},0},
    {204,"Squirrel","squirrel","nut","","base break case catch class clone continue const default delete else enum extends for foreach function if in local resume return static switch this throw try typeof while yield constructor instanceof",NULL,"true false null",NULL,{"//","#"},BLOCK_C,STR_C,FLAG_CHAR_LITERAL,0,{0},0},
    {205,"GDScript","gdscript","gd","project.godot","if elif else for while match break continue pass return class class_name extends is in as self tool signal func static const enum var onready export setget breakpoint preload await yield assert void and or not super","int float bool String Vector2 Vector2i Vector3 Vector3i Vector4 Color Rect2 Transform2D Transform3D Basis Quaternion Array Dictionary Node Node2D Node3D Object Resource PackedScene Callable Signal","true false null PI TAU INF NAN",NULL,LINE_HASH,BLOCK_NONE,STR_PY,FLAG_ANNOTATIONS,0,{0},0},
    {206,"Godot Shader","gdshader","gdshader gdshaderinc","",KW_C " shader_type render_mode uniform varying instance global group_uniforms in out inout flat smooth lowp mediump highp discard","void bool bvec2 bvec3 bvec4 int ivec2 ivec3 ivec4 uint uvec2 uvec3 uvec4 float vec2 vec3 vec4 mat2 mat3 mat4 sampler2D isampler2D usampler2D sampler2DArray sampler3D samplerCube",NULL,NULL,LINE_C,BLOCK_C,STR_NONE,FLAG_PREPROCESSOR,0,{0},0},
    {207,"Pine Script","pinescript","pine","","indicator strategy library study import export method type var varip if else for to by while switch and or not plot plotshape hline fill input request","int float bool color string line label box table array matrix map series simple const","true false na",NULL,LINE_C,BLOCK_NONE,STR_DQ_SQ,FLAG_ANNOTATIONS,0,{0},0},
    {208,"MQL","mql","mq4 mq5 mqh","",KW_C " input extern sinput property import export override class public private protected virtual delete new this template typename","bool char uchar short ushort int uint long ulong float double string color datetime void",NULL,NULL,LINE_C,BLOCK_C,STR_C,FLAG_PREPROCESSOR|FLAG_CHAR_LITERAL,0,{0},0},
    {209,"Vyper","vyper","vy vyi","",KW_PY " event struct interface implements indexed public view pure payable nonpayable nonreentrant external internal deploy log extcall staticcall immutable constant flag","address bool int8 int128 int256 uint8 uint256 decimal bytes32 Bytes String DynArray HashMap","True False None",NULL,LINE_HASH,BLOCK_NONE,STR_PY,FLAG_ANNOTATIONS,0,{0},0},
    {210,"Sway","sway","sw","Forc.toml",KW_RUST " contract script predicate library abi storage configurable","u8 u16 u32 u64 u256 b256 bool str Address ContractId Identity Vec Option Result","true false",NULL,LINE_C,BLOCK_C,STR_DQ,FLAG_ANNOTATIONS,0,{0},0},
    {211,"Clarity","clarity","clar","Clarinet.toml","define-public define-private define-read-only define-constant define-data-var define-map define-fungible-token define-non-fungible-token define-trait impl-trait use-trait let begin if match asserts! unwrap! unwrap-panic try! ok err some none map-get? map-set map-insert map-delete var-get var-set","int uint bool principal buff string-ascii string-utf8 list tuple optional response","true false none tx-sender block-height",NULL,LINE_SEMI,BLOCK_NONE,STR_DQ,FLAG_HYPHEN_IDENT,0,{0},0},
    {212,"Red","red","red reds","","func function does has make if either unless case switch while until loop repeat foreach forall return exit break continue do reduce compose print probe context object attempt try catch throw",NULL,"true false none on off yes no",NULL,LINE_SEMI,BLOCK_NONE,STR_DQ,FLAG_HYPHEN_IDENT|FLAG_CASE_INSENSITIVE,0,{0},0},
    {213,"Factor","factor","factor","","USING: USE: IN: TUPLE: SYMBOL: CONSTANT: GENERIC: M: HOOK: MACRO: MEMO: if when unless cond case dup drop swap over rot nip keep bi tri each map filter reduce",NULL,"t f",NULL,{"! ","#!"},BLOCK_NONE,STR_DQ,FLAG_HYPHEN_IDENT,0,{0},0},
    {214,"APL","apl","apl dyalog aplf apln aplc","",NULL,NULL,NULL,NULL,{"\xe2\x8d\x9d"},BLOCK_NONE,{{"'","'"}},FLAG_NO_ESCAPE,0,{0},0},
    {215,"BQN","bqn","bqn","",NULL,NULL,NULL,NULL,LINE_HASH,BLOCK_NONE,STR_DQ_SQ,FLAG_NO_ESCAPE,0,{0},0},
    {216,"Uiua","uiua","ua","",NULL,NULL,NULL,NULL,LINE_HASH,BLOCK_NONE,STR_DQ,0,0,{0},0},
    {217,"J","j","ijs ijt","",NULL,NULL,NULL,NULL,{"NB."},BLOCK_NONE,{{"'","'"}},FLAG_NO_ESCAPE,0,{0},0},
    {218,"Dafny","dafny","dfy","","method function predicate lemma class trait datatype codatatype type newtype module import export opened var ghost static const requires ensures modifies reads decreases invariant assert assume if then else while for return returns new this old fresh forall exists match case calc label break continue yield print","int nat real bool char string seq set multiset map array object","true false null",NULL,LINE_C,BLOCK_C,STR_C,FLAG_CHAR_LITERAL|FLAG_PRIME_IDENT,0,{0},0},
    {219,"TLA+","tla","tla","","MODULE EXTENDS CONSTANT CONSTANTS VARIABLE VARIABLES ASSUME THEOREM LEMMA PROOF BY DEF QED LET IN IF THEN ELSE CASE OTHER CHOOSE EXCEPT DOMAIN SUBSET UNION ENABLED UNCHANGED INSTANCE WITH LOCAL RECURSIVE",NULL,"TRUE FALSE",NULL,{"\\*"},BLOCK_OCAML,STR_DQ,FLAG_PRIME_IDENT,0,{0},0},
    {220,"Alloy","alloy","als","","module open as sig abstract extends in one lone some set seq all no disj fact fun pred assert check run for but exactly let iden univ none and or not implies iff else",NULL,NULL,NULL,{"--","//"},BLOCK_C,STR_DQ,0,0,{0},0},
    {221,"Isabelle","isabelle","thy","ROOT","theory imports begin end lemma theorem corollary proof qed by apply done oops sorry definition fun function primrec datatype record locale context assumes shows fixes obtain have show then hence thus moreover ultimately using unfolding where",NULL,"True False",NULL,LINE_NONE,BLOCK_OCAML,STR_DQ,0,0,{0},0},
    {222,"SMT-LIB","smtlib","smt2 smt","","declare-fun declare-const declare-sort declare-datatypes define-fun define-sort assert check-sat get-model get-value push pop set-logic set-option set-info exit forall exists let ite and or not","Int Real Bool Array BitVec String",NULL,NULL,LINE_SEMI,BLOCK_NONE,STR_DQ,FLAG_HYPHEN_IDENT,0,{0},0},
    {223,"Promela","promela","pml prom","","proctype init active chan of byte bit bool short int mtype typedef if fi do od atomic d_step else break goto skip run printf assert never trace notrace inline unless timeout len empty full nempty nfull provided hidden show",NULL,"true false",NULL,LINE_C,BLOCK_C,STR_DQ,FLAG_PREPROCESSOR,0,{0},0},
    {224,"Modelica","modelica","mo","package.mo","model class connector record block type package function operator extends import within encapsulated partial final replaceable redeclare inner outer parameter constant discrete input output flow stream equation algorithm initial when elsewhen if elseif else then for loop while end annotation each der time","Real Integer Boolean String","true false",NULL,LINE_C,BLOCK_C,STR_DQ,0,0,{0},0},
    {225,"Bluespec","bluespec","bsv bs","","package endpackage import export interface endinterface module endmodule method endmethod rule endrule function endfunction typedef struct enum union tagged deriving let return if else case endcase matches begin end for while provisos instance endinstance action endaction actionvalue endactionvalue","Bit UInt Int Bool Reg Wire FIFO Vector Maybe",NULL,NULL,LINE_C,BLOCK_C,STR_DQ,FLAG_PREPROCESSOR,0,{0},0},
    {226,"Caddyfile","caddyfile","caddyfile","Caddyfile","reverse_proxy file_server root encode tls log route handle handle_path redir rewrite respond header basicauth import php_fastcgi try_files templates uri vars bind",NULL,NULL,NULL,LINE_HASH,BLOCK_NONE,{{"`","`"},{"\"","\""}},FLAG_VARIABLES|FLAG_HYPHEN_IDENT,0,{0},0},
    {227,"HAProxy","haproxy","haproxy","haproxy.cfg","global defaults frontend backend listen bind mode server balance option timeout acl use_backend default_backend http-request http-response tcp-request stats maxconn log user group daemon",NULL,NULL,NULL,LINE_HASH,BLOCK_NONE,STR_DQ,FLAG_HYPHEN_IDENT,0,{0},0},
    {228,"Crontab","crontab","cron crontab","crontab","SHELL PATH MAILTO HOME CRON_TZ",NULL,NULL,NULL,LINE_HASH,BLOCK_NONE,STR_NONE,FLAG_LINE_COMMENT_AT_START,0,{0},0},
    {229,"pip requirements","pip-requirements","pip","requirements.txt requirements-dev.txt requirements-test.txt constraints.txt dev-requirements.txt",NULL,NULL,NULL,NULL,LINE_HASH,BLOCK_NONE,STR_NONE,FLAG_HYPHEN_IDENT,0,{0},0},
    {230,"Ignore file","ignore","ignore","CODEOWNERS .gitignore_global .hgignore .eslintignore .prettierignore .stylelintignore .vscodeignore .helmignore .gcloudignore .slugignore",NULL,NULL,NULL,NULL,LINE_HASH,BLOCK_NONE,STR_NONE,FLAG_LINE_COMMENT_AT_START,0,{0},0},
    {231,"Procfile","procfile","procfile","Procfile Procfile.dev",NULL,NULL,NULL,NULL,LINE_HASH,BLOCK_NONE,STR_DQ_SQ,FLAG_KEY_VALUE,0,{0},0},
    {232,"Quarto","quarto","qmd","",NULL,NULL,NULL,NULL,LINE_NONE,BLOCK_HTML,STR_NONE,FLAG_MARKDOWN,0,{0},0},
    {233,"R Markdown","rmarkdown","rmd","",NULL,NULL,NULL,NULL,LINE_NONE,BLOCK_HTML,STR_NONE,FLAG_MARKDOWN,0,{0},0},
    {234,"Wiki markup","wikitext","wiki mediawiki wikitext","",NULL,NULL,NULL,NULL,LINE_NONE,BLOCK_HTML,STR_NONE,FLAG_MARKDOWN|FLAG_DOC_EQ_HEADINGS,0,{0},0},
    {235,"BBCode","bbcode","bbcode bbc","",NULL,NULL,NULL,NULL,LINE_NONE,BLOCK_NONE,STR_NONE,FLAG_MARKDOWN,0,{0},0},
    {236,"Djot","djot","dj djot","",NULL,NULL,NULL,NULL,LINE_NONE,BLOCK_NONE,STR_NONE,FLAG_MARKDOWN,0,{0},0},
    {237,"Gemtext","gemtext","gmi gemini","",NULL,NULL,NULL,NULL,LINE_NONE,BLOCK_NONE,STR_NONE,FLAG_MARKDOWN,0,{0},0},
    {238,"Hosts","hosts","hosts","hosts",NULL,NULL,"localhost",NULL,LINE_HASH,BLOCK_NONE,STR_NONE,0,0,{0},0},
    {239,"OpenSCAD","openscad","scad","","module function include use if else for let each assert echo children intersection_for cube sphere cylinder polyhedron square circle polygon text translate rotate scale resize mirror multmatrix color offset hull minkowski union difference intersection linear_extrude rotate_extrude import projection surface render",NULL,"true false undef PI",NULL,LINE_C,BLOCK_C,STR_DQ,FLAG_VARIABLES,0,{0},0},
    {240,"G-code","gcode","gcode gco nc ngc tap","",NULL,NULL,NULL,NULL,{";"},{{"(",")"}},STR_NONE,FLAG_CASE_INSENSITIVE,0,{0},0}
};

#define BUILTIN_COUNT ((int)(sizeof BUILTINS / sizeof BUILTINS[0]))
#define GENERIC_MODE 21
#define PLAIN_MODE 20

static Language custom_languages[MAX_CUSTOM_LANGUAGES];
static int custom_count;

static int ascii_lower(int c) {
    return c >= 'A' && c <= 'Z' ? c + 32 : c;
}

static int equal_ci(const char *a, const char *b) {
    if (!a || !b) return 0;
    while (*a && *b) {
        if (ascii_lower((unsigned char)*a) != ascii_lower((unsigned char)*b))
            return 0;
        a++; b++;
    }
    return *a == *b;
}

static const Language *language_for_mode(int mode) {
    int i;
    for (i = 0; i < custom_count; i++)
        if (custom_languages[i].mode == mode) return &custom_languages[i];
    for (i = 0; i < BUILTIN_COUNT; i++)
        if (BUILTINS[i].mode == mode) return &BUILTINS[i];
    for (i = 0; i < BUILTIN_COUNT; i++)
        if (BUILTINS[i].mode == GENERIC_MODE) return &BUILTINS[i];
    return &BUILTINS[0];
}

int syntax_language_count(void) {
    return BUILTIN_COUNT + custom_count;
}

int syntax_language_mode_at(int index) {
    if (index < 0) return 0;
    if (index < BUILTIN_COUNT) return BUILTINS[index].mode;
    index -= BUILTIN_COUNT;
    if (index < custom_count) return custom_languages[index].mode;
    return 0;
}

const char *syntax_language_name(int mode) {
    if (mode == 0) return "Auto";
    return language_for_mode(mode)->name;
}

const char *syntax_language_id(int mode) {
    if (mode == 0) return "plaintext";
    return language_for_mode(mode)->id;
}

int syntax_language_is_custom(int mode) {
    return language_for_mode(mode)->custom;
}

int syntax_language_is_plain(int mode) {
    return mode == 0 || (language_for_mode(mode)->flags & FLAG_PLAIN) != 0;
}

const char *syntax_classic_language(int mode) {
    if (mode == 0) return "text";
    return language_for_mode(mode)->classic;
}

int syntax_custom_language_count(void) {
    return custom_count;
}

size_t syntax_builtin_extensions(char *out, size_t cap) {
    size_t len = 0;
    int i, pass;
    if (!out || !cap) return 0;
    out[0] = 0;
    for (i = 0; i < BUILTIN_COUNT; i++) {
        for (pass = 0; pass < 2; pass++) {
            const char *list = pass ? BUILTINS[i].filenames : BUILTINS[i].extensions;
            if (!list) continue;
            while (*list) {
                size_t n;
                while (*list == ' ') list++;
                n = strcspn(list, " ");
                if (n && len + n + 2 < cap) {
                    size_t k;
                    if (len) out[len++] = ' ';
                    for (k = 0; k < n; k++) out[len++] = (char)ascii_lower((unsigned char)list[k]);
                    out[len] = 0;
                }
                list += n;
            }
        }
    }
    return len;
}

static int list_contains_token(const char *list, const char *token, size_t len,
                               int case_insensitive) {
    if (!list) return 0;
    while (*list) {
        const char *start;
        size_t n, i;
        while (*list == ' ' || *list == '\t') list++;
        if (!*list) break;
        start = list;
        while (*list && *list != ' ' && *list != '\t') list++;
        n = (size_t)(list - start);
        if (n != len) continue;
        for (i = 0; i < n; i++) {
            int a = (unsigned char)start[i], b = (unsigned char)token[i];
            if (case_insensitive) {
                a = ascii_lower(a); b = ascii_lower(b);
            }
            if (a != b) break;
        }
        if (i == n) return 1;
    }
    return 0;
}

static const char *basename_of(const char *path) {
    const char *slash;
    if (!path) return "";
    slash = strrchr(path, '/');
    return slash ? slash + 1 : path;
}

static int filename_matches(const Language *lang, const char *base) {
    const char *list = lang->filenames;
    if (!list) return 0;
    while (*list) {
        const char *start;
        size_t n;
        while (*list == ' ') list++;
        if (!*list) break;
        start = list;
        while (*list && *list != ' ') list++;
        n = (size_t)(list - start);
        if (strlen(base) == n && !strncasecmp(base, start, n)) return 1;
    }
    return 0;
}

static int extension_match_length(const Language *lang, const char *base) {
    const char *list = lang->extensions;
    size_t base_len = strlen(base);
    int best = 0;
    if (!list) return 0;
    while (*list) {
        const char *start;
        size_t n;
        while (*list == ' ') list++;
        if (!*list) break;
        start = list;
        while (*list && *list != ' ') list++;
        n = (size_t)(list - start);
        if (n && base_len > n + 1 && base[base_len - n - 1] == '.' &&
            !strncasecmp(base + base_len - n, start, n) && (int)n > best)
            best = (int)n;
    }
    return best;
}

static int mode_for_id(const char *id) {
    int i;
    for (i = 0; i < custom_count; i++)
        if (equal_ci(custom_languages[i].id, id)) return custom_languages[i].mode;
    for (i = 0; i < BUILTIN_COUNT; i++)
        if (equal_ci(BUILTINS[i].id, id)) return BUILTINS[i].mode;
    return -1;
}

static int detect_shebang(const char *line) {
    static const struct { const char *name; const char *id; } map[] = {
        {"python", "python"}, {"python3", "python"}, {"pypy", "python"},
        {"node", "javascript"}, {"nodejs", "javascript"}, {"deno", "typescript"},
        {"bun", "typescript"}, {"ruby", "ruby"}, {"perl", "perl"},
        {"php", "php"}, {"lua", "lua"}, {"luajit", "lua"},
        {"sh", "shellscript"}, {"bash", "shellscript"}, {"zsh", "shellscript"},
        {"ksh", "shellscript"}, {"fish", "fish"}, {"pwsh", "powershell"},
        {"powershell", "powershell"}, {"Rscript", "r"}, {"julia", "julia"},
        {"groovy", "groovy"}, {"osascript", "generic"}, {"tclsh", "tcl"},
        {"wish", "tcl"}, {"awk", "awk"}, {"gawk", "awk"}, {"mawk", "awk"},
        {"sed", "generic"}, {"make", "makefile"}, {"cmake", "cmake"},
        {"nix-shell", "nix"}, {"runhaskell", "haskell"}, {"runghc", "haskell"},
        {"ocaml", "ocaml"}, {"elixir", "elixir"}, {"erl", "erlang"},
        {"escript", "erlang"}, {"sbcl", "lisp"}, {"clisp", "lisp"},
        {"racket", "scheme"}, {"guile", "scheme"}, {"chez", "scheme"},
        {"swift", "swift"}, {"kotlin", "kotlin"}, {"scala", "scala"},
        {"dart", "dart"}, {"go", "go"}, {"rust-script", "rust"},
        {"zig", "zig"}, {"nim", "nim"}, {"crystal", "crystal"}
    };
    char token[128];
    const char *p = line;
    size_t i;
    if (!p || p[0] != '#' || p[1] != '!') return -1;
    p += 2;
    while (*p == ' ' || *p == '\t') p++;
    for (;;) {
        const char *start = p, *base;
        size_t n;
        while (*p && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') p++;
        n = (size_t)(p - start);
        if (!n) return -1;
        if (n >= sizeof token) n = sizeof token - 1;
        memcpy(token, start, n); token[n] = 0;
        base = basename_of(token);
        if (!strcmp(base, "env")) {
            while (*p == ' ' || *p == '\t') p++;
            if (*p == '-') {
                while (*p && *p != ' ' && *p != '\t') p++;
                while (*p == ' ' || *p == '\t') p++;
            }
            continue;
        }
        /* Strip a trailing version, e.g. python3.12 -> python. */
        {
            char clean[128];
            size_t k = 0;
            while (base[k] && !(base[k] >= '0' && base[k] <= '9') && k + 1 < sizeof clean) {
                clean[k] = base[k]; k++;
            }
            clean[k] = 0;
            for (i = 0; i < sizeof map / sizeof map[0]; i++) {
                if (equal_ci(base, map[i].name) || equal_ci(clean, map[i].name))
                    return mode_for_id(map[i].id);
            }
        }
        return -1;
    }
}

int syntax_detect_language(const char *filename, const char *first_line) {
    const char *base = basename_of(filename ? filename : "");
    int i, mode, best_mode = -1, best_len = 0;

    if (first_line && (mode = detect_shebang(first_line)) >= 0) return mode;

    /* Custom definitions intentionally win over built-ins. */
    for (i = 0; i < custom_count; i++)
        if (filename_matches(&custom_languages[i], base))
            return custom_languages[i].mode;
    for (i = 0; i < BUILTIN_COUNT; i++)
        if (filename_matches(&BUILTINS[i], base)) return BUILTINS[i].mode;

    for (i = 0; i < custom_count; i++) {
        int len = extension_match_length(&custom_languages[i], base);
        if (len > best_len) {
            best_len = len;
            best_mode = custom_languages[i].mode;
        }
    }
    if (best_mode >= 0) return best_mode;

    for (i = 0; i < BUILTIN_COUNT; i++) {
        int len = extension_match_length(&BUILTINS[i], base);
        if (len > best_len) {
            best_len = len;
            best_mode = BUILTINS[i].mode;
        }
    }
    if (best_mode >= 0) return best_mode;

    if (first_line) {
        const char *p = first_line;
        while (*p == ' ' || *p == '\t') p++;
        if (!strncasecmp(p, "<?xml", 5)) return mode_for_id("xml");
        if (!strncasecmp(p, "<!doctype html", 14) || !strncasecmp(p, "<html", 5))
            return mode_for_id("html");
        if (*p == '{' || *p == '[') return mode_for_id("json");
        if (!strncmp(p, "#include", 8)) return mode_for_id("c");
        if (!strncmp(p, "package main", 12)) return mode_for_id("go");
        if (!strncmp(p, "fn main", 7)) return mode_for_id("rust");
        if (!strncmp(p, "defmodule", 9)) return mode_for_id("elixir");
        if (!strncmp(p, "---", 3)) return mode_for_id("yaml");
    }

    /* Unknown files still get useful generic highlighting.  Explicit
     * Plain text remains available in the language picker. */
    return GENERIC_MODE;
}

static void emit_token(SynToken *out, size_t cap, size_t *count,
                       size_t start, size_t end, int kind) {
    if (end > start && out && *count < cap) {
        out[*count].start = (uint32_t)start;
        out[*count].end = (uint32_t)end;
        out[*count].kind = (uint8_t)kind;
        (*count)++;
    }
}

static int starts_with(const char *text, size_t len, size_t pos, const char *prefix) {
    size_t n;
    if (!prefix) return 0;
    n = strlen(prefix);
    return pos <= len && n <= len - pos && !memcmp(text + pos, prefix, n);
}

static int starts_with_ci(const char *text, size_t len, size_t pos, const char *prefix) {
    size_t n, i;
    if (!prefix) return 0;
    n = strlen(prefix);
    if (pos > len || n > len - pos) return 0;
    for (i = 0; i < n; i++)
        if (ascii_lower((unsigned char)text[pos + i]) !=
            ascii_lower((unsigned char)prefix[i]))
            return 0;
    return 1;
}

static int ident_start(unsigned char c) {
    return isalpha(c) || c == '_' || c >= 128;
}

static int ident_char(unsigned char c) {
    return isalnum(c) || c == '_' || c >= 128;
}

static int word_in(const Language *lang, const char *word, size_t len,
                   const char *list) {
    return list_contains_token(list, word, len,
                               (lang->flags & FLAG_CASE_INSENSITIVE) != 0);
}

static size_t scan_until(const Language *lang, const char *text, size_t len,
                         size_t pos, const char *end, int string_kind) {
    size_t end_len = strlen(end);
    while (pos < len) {
        if (starts_with(text, len, pos, end)) {
            /* Pascal/SQL-style doubled quote escape. */
            if ((lang->flags & FLAG_NO_ESCAPE) && end_len == 1 &&
                pos + 1 < len && text[pos + 1] == end[0]) {
                pos += 2;
                continue;
            }
            return pos + end_len;
        }
        if (string_kind && !(lang->flags & FLAG_NO_ESCAPE) && text[pos] == '\\' &&
            pos + 1 < len &&
            !((lang->flags & FLAG_NO_ESCAPE_BACKTICK) && end[0] == '`')) {
            pos += 2;
            continue;
        }
        pos++;
    }
    return pos;
}

static int pair_is_multiline(const SyntaxPair *pair) {
    return strlen(pair->start) > 1 || strlen(pair->end) > 1 ||
           pair->start[0] == '`';
}

static size_t skip_spaces(const char *text, size_t len, size_t pos) {
    while (pos < len && (text[pos] == ' ' || text[pos] == '\t')) pos++;
    return pos;
}

static int only_spaces_before(const char *text, size_t pos) {
    size_t i;
    for (i = 0; i < pos; i++)
        if (text[i] != ' ' && text[i] != '\t' && text[i] != '\r') return 0;
    return 1;
}

static void tokenize_markup(const Language *lang, const char *text, size_t len,
                            SynToken *out, size_t cap, size_t *count,
                            uint8_t *state) {
    size_t i = 0;
    (void)lang;
    while (i < len) {
        size_t start = i;
        if (*state >= 1 && *state <= MAX_BLOCK_COMMENTS) {
            const SyntaxPair *pair = &lang->blocks[*state - 1];
            if (pair->end) {
                i = scan_until(lang, text, len, i, pair->end, 0);
                if (i <= len && i >= strlen(pair->end) &&
                    starts_with(text, len, i - strlen(pair->end), pair->end))
                    *state = 0;
                emit_token(out, cap, count, start, i, SYN_COMMENT);
                continue;
            }
            *state = 0;
        }
        if (starts_with(text, len, i, "<!--")) {
            i = scan_until(lang, text, len, i + 4, "-->", 0);
            if (!(i >= 3 && starts_with(text, len, i - 3, "-->"))) *state = 1;
            emit_token(out, cap, count, start, i, SYN_COMMENT);
            continue;
        }
        if (text[i] == '<' && i + 1 < len &&
            (isalpha((unsigned char)text[i + 1]) || text[i + 1] == '/' ||
             text[i + 1] == '!' || text[i + 1] == '?')) {
            emit_token(out, cap, count, i, i + 1, SYN_OPERATOR);
            i++;
            if (i < len && (text[i] == '/' || text[i] == '!' || text[i] == '?')) {
                emit_token(out, cap, count, i, i + 1, SYN_OPERATOR);
                i++;
            }
            start = i;
            while (i < len && (ident_char((unsigned char)text[i]) ||
                               text[i] == '-' || text[i] == ':' || text[i] == '.'))
                i++;
            emit_token(out, cap, count, start, i, SYN_KEYWORD);
            while (i < len && text[i] != '>') {
                if (text[i] == ' ' || text[i] == '\t' || text[i] == '/') {
                    i++;
                    continue;
                }
                if (text[i] == '"' || text[i] == '\'') {
                    char quote[2] = {text[i], 0};
                    start = i;
                    i = scan_until(lang, text, len, i + 1, quote, 1);
                    emit_token(out, cap, count, start, i, SYN_STRING);
                    continue;
                }
                if (ident_start((unsigned char)text[i]) || text[i] == '@' ||
                    text[i] == ':' || text[i] == '#') {
                    start = i;
                    while (i < len && (ident_char((unsigned char)text[i]) ||
                                       text[i] == '-' || text[i] == ':' ||
                                       text[i] == '.' || text[i] == '@'))
                        i++;
                    emit_token(out, cap, count, start, i, SYN_TYPE);
                    continue;
                }
                emit_token(out, cap, count, i, i + 1, SYN_OPERATOR);
                i++;
            }
            if (i < len && text[i] == '>') {
                emit_token(out, cap, count, i, i + 1, SYN_OPERATOR);
                i++;
            }
            continue;
        }
        i++;
    }
}

static int tokenize_special_line(const Language *lang, const char *text,
                                 size_t len, SynToken *out, size_t cap,
                                 size_t *count) {
    if (lang->flags & FLAG_DIFF) {
        int kind = SYN_TEXT;
        if (starts_with(text, len, 0, "diff ") || starts_with(text, len, 0, "index ") ||
            starts_with(text, len, 0, "---") || starts_with(text, len, 0, "+++"))
            kind = SYN_TYPE;
        else if (len && text[0] == '+') kind = SYN_STRING;
        else if (len && text[0] == '-') kind = SYN_PREPROCESSOR;
        else if (starts_with(text, len, 0, "@@")) kind = SYN_FUNCTION;
        if (kind != SYN_TEXT) {
            emit_token(out, cap, count, 0, len, kind);
            return 1;
        }
        return 0;
    }
    return 0;
}


/* ---------------------------------------------------------------------
 * Prose/markup documents: Markdown, MDX, AsciiDoc, Org, reStructuredText,
 * Textile, Typst and friends.  Line structure (headings, lists, quotes,
 * fences, tables) plus inline emphasis, code spans and links.
 * State DOC_FENCE marks the inside of a fenced/delimited code block so
 * its contents (for example Python "# comments") are not read as prose.
 * ------------------------------------------------------------------- */
#define DOC_FENCE 0xF0
#define DOC_COMMENT_BLOCK 0xF1

static int doc_line_is(const char *text, size_t len, size_t first, char ch, size_t min) {
    size_t i = first, n = 0;
    while (i < len && (text[i] == ch || text[i] == ' ' || text[i] == '\t')) {
        if (text[i] == ch) n++;
        i++;
    }
    while (i < len && (text[i] == '\r' || text[i] == '\n')) i++;
    return i == len && n >= min;
}

static int doc_is_fence(const Language *lang, const char *text, size_t len, size_t first) {
    if (starts_with(text, len, first, "```") || starts_with(text, len, first, "~~~")) return 1;
    if ((lang->flags & FLAG_DOC_EQ_HEADINGS) && !(lang->flags & FLAG_DOC_HASH_FUNCS) &&
        (doc_line_is(text, len, 0, '-', 4) || doc_line_is(text, len, 0, '.', 4)))
        return 1; /* AsciiDoc listing/literal blocks */
    if ((lang->flags & FLAG_DOC_ORG) &&
        (starts_with_ci(text, len, first, "#+begin_src") || starts_with_ci(text, len, first, "#+begin_example") ||
         starts_with_ci(text, len, first, "#+end_src") || starts_with_ci(text, len, first, "#+end_example")))
        return 1;
    return 0;
}

static int doc_word_char(unsigned char c) { return isalnum(c) || c >= 0x80; }

static void doc_inline(const Language *lang, const char *text, size_t len, size_t i,
                       SynToken *out, size_t cap, size_t *count) {
    while (i < len) {
        unsigned char c = (unsigned char)text[i];
        size_t start = i;
        /* code spans: `x`, ``x``, and Org =x= ~x~ */
        if (c == '`' || ((lang->flags & FLAG_DOC_ORG) && (c == '=' || c == '~') &&
                         (i == 0 || !doc_word_char((unsigned char)text[i - 1])))) {
            size_t n = 0, k;
            while (i + n < len && text[i + n] == (char)c) n++;
            for (k = i + n; k + n <= len; k++) {
                size_t m = 0;
                while (m < n && text[k + m] == (char)c) m++;
                if (m == n && k > i + n) {
                    emit_token(out, cap, count, start, k + n, SYN_STRING);
                    i = k + n;
                    goto next;
                }
            }
            i += n;
            continue;
        }
        /* links: [text](url), ![alt](url), [[target][desc]], <http://...> */
        if (c == '[' || (c == '!' && i + 1 < len && text[i + 1] == '[')) {
            size_t open = c == '!' ? i + 1 : i, close;
            if (open + 1 < len && text[open + 1] == '[') {
                const char *end = NULL;
                size_t k;
                for (k = open + 2; k + 1 < len; k++)
                    if (text[k] == ']' && text[k + 1] == ']') { end = text + k; break; }
                if (end) {
                    emit_token(out, cap, count, start, (size_t)(end - text) + 2, SYN_FUNCTION);
                    i = (size_t)(end - text) + 2;
                    continue;
                }
            }
            for (close = open + 1; close < len && text[close] != ']'; close++) {}
            if (close < len && close > open + 1) {
                emit_token(out, cap, count, start, close + 1, SYN_FUNCTION);
                i = close + 1;
                if (i < len && text[i] == '(') {
                    size_t e = i;
                    while (e < len && text[e] != ')') e++;
                    if (e < len) e++;
                    emit_token(out, cap, count, i, e, SYN_STRING);
                    i = e;
                } else if ((lang->flags & FLAG_DOC_RST) && i < len && text[i] == '_') i++;
                continue;
            }
        }
        if (starts_with(text, len, i, "http://") || starts_with(text, len, i, "https://")) {
            while (i < len && text[i] != ' ' && text[i] != '\t' && text[i] != ')' && text[i] != '>' &&
                   text[i] != ']')
                i++;
            emit_token(out, cap, count, start, i, SYN_STRING);
            continue;
        }
        /* emphasis: *x* **x** _x_ __x__ (and Org /x/ +x+) */
        if (c == '*' || c == '_' || ((lang->flags & FLAG_DOC_ORG) && (c == '/' || c == '+'))) {
            size_t n = 0, k;
            int boundary = i == 0 || !doc_word_char((unsigned char)text[i - 1]);
            while (i + n < len && text[i + n] == (char)c && n < 3) n++;
            if (boundary && i + n < len && text[i + n] != ' ' && text[i + n] != '\t') {
                for (k = i + n + 1; k + n <= len; k++) {
                    size_t m = 0;
                    while (m < n && text[k + m] == (char)c) m++;
                    if (m == n && text[k - 1] != ' ' &&
                        (k + n >= len || !doc_word_char((unsigned char)text[k + n]) || c == '*')) {
                        emit_token(out, cap, count, start, k + n, n >= 2 ? SYN_KEYWORD : SYN_TYPE);
                        i = k + n;
                        goto next;
                    }
                }
            }
            i += n;
            continue;
        }
        /* Typst/LaTeX-ish inline math $x$ and #function calls */
        if ((lang->flags & FLAG_DOC_HASH_FUNCS) && c == '$') {
            size_t k = i + 1;
            while (k < len && text[k] != '$') k++;
            if (k < len) {
                emit_token(out, cap, count, start, k + 1, SYN_NUMBER);
                i = k + 1;
                continue;
            }
        }
        if ((lang->flags & FLAG_DOC_HASH_FUNCS) && c == '#' && i + 1 < len &&
            (isalpha((unsigned char)text[i + 1]))) {
            i++;
            while (i < len && (ident_char((unsigned char)text[i]) || text[i] == '-' || text[i] == '.')) i++;
            emit_token(out, cap, count, start, i, SYN_PREPROCESSOR);
            continue;
        }
        if (c == '<' && starts_with(text, len, i, "<!--")) {
            const char *end = NULL;
            size_t k;
            for (k = i + 4; k + 2 < len; k++)
                if (starts_with(text, len, k, "-->")) { end = text + k; break; }
            i = end ? (size_t)(end - text) + 3 : len;
            emit_token(out, cap, count, start, i, SYN_COMMENT);
            continue;
        }
        if (c == '|' ) { emit_token(out, cap, count, i, i + 1, SYN_OPERATOR); i++; continue; }
        if (c == '\\' && i + 1 < len) { i += 2; continue; }
        i++;
        continue;
    next:;
    }
}

static uint8_t tokenize_document(const Language *lang, const char *text, size_t len,
                                 uint8_t state, SynToken *out, size_t cap, size_t *count) {
    size_t first = skip_spaces(text, len, 0), i;
    int k;
    if (state == DOC_FENCE) {
        if (doc_is_fence(lang, text, len, first)) {
            emit_token(out, cap, count, first, len, SYN_STRING);
            return 0;
        }
        return DOC_FENCE; /* code inside a fence stays plain */
    }
    if (state == DOC_COMMENT_BLOCK || (state >= 1 && state <= MAX_BLOCK_COMMENTS)) {
        const SyntaxPair *pair = state == DOC_COMMENT_BLOCK ? NULL : &lang->blocks[state - 1];
        if (pair && pair->end) {
            i = scan_until(lang, text, len, 0, pair->end, 0);
            emit_token(out, cap, count, 0, i, SYN_COMMENT);
            if (i >= strlen(pair->end) && starts_with(text, len, i - strlen(pair->end), pair->end)) {
                doc_inline(lang, text, len, i, out, cap, count);
                return 0;
            }
            return state;
        }
        emit_token(out, cap, count, 0, len, SYN_COMMENT);
        if ((lang->flags & FLAG_DOC_EQ_HEADINGS) && doc_line_is(text, len, 0, '/', 4)) return 0;
        if ((lang->flags & FLAG_DOC_ORG) && starts_with_ci(text, len, first, "#+end_comment")) return 0;
        return state;
    }
    if (first >= len) return 0;
    if (doc_is_fence(lang, text, len, first)) {
        size_t info = first;
        while (info < len && (text[info] == '`' || text[info] == '~')) info++;
        emit_token(out, cap, count, first, info > first ? info : len, SYN_STRING);
        if (info > first && info < len) emit_token(out, cap, count, info, len, SYN_TYPE);
        return DOC_FENCE;
    }
    /* block comments: <!-- --> (lang->blocks), AsciiDoc ////, Org #+begin_comment */
    if ((lang->flags & FLAG_DOC_EQ_HEADINGS) && doc_line_is(text, len, 0, '/', 4)) {
        emit_token(out, cap, count, 0, len, SYN_COMMENT);
        return DOC_COMMENT_BLOCK;
    }
    if ((lang->flags & FLAG_DOC_ORG) && starts_with_ci(text, len, first, "#+begin_comment")) {
        emit_token(out, cap, count, 0, len, SYN_COMMENT);
        return DOC_COMMENT_BLOCK;
    }
    for (k = 0; k < MAX_BLOCK_COMMENTS && lang->blocks[k].start; k++) {
        if (starts_with(text, len, first, lang->blocks[k].start)) {
            size_t sl = strlen(lang->blocks[k].start);
            i = scan_until(lang, text, len, first + sl, lang->blocks[k].end, 0);
            emit_token(out, cap, count, first, i, SYN_COMMENT);
            if (!(i >= first + sl + strlen(lang->blocks[k].end) &&
                  starts_with(text, len, i - strlen(lang->blocks[k].end), lang->blocks[k].end)))
                return (uint8_t)(k + 1);
            doc_inline(lang, text, len, i, out, cap, count);
            return 0;
        }
    }
    /* whole-line comments */
    for (k = 0; k < MAX_LINE_COMMENTS && lang->line_comments[k]; k++) {
        const char *lc = lang->line_comments[k];
        if (starts_with(text, len, (lang->flags & FLAG_LINE_COMMENT_AT_START) ? 0 : first, lc) &&
            !((lang->flags & FLAG_DOC_ORG) && starts_with(text, len, first, "#+"))) {
            emit_token(out, cap, count, first, len, SYN_COMMENT);
            return 0;
        }
    }
    /* metadata: Org #+KEY:, AsciiDoc :attr:, rST .. directive::, front matter */
    if (((lang->flags & FLAG_DOC_ORG) && starts_with(text, len, first, "#+")) ||
        ((lang->flags & FLAG_DOC_EQ_HEADINGS) && !(lang->flags & FLAG_DOC_HASH_FUNCS) &&
         first == 0 && text[0] == ':' && len > 2 && memchr(text + 1, ':', len - 1)) ||
        ((lang->flags & FLAG_DOC_EQ_HEADINGS) && !(lang->flags & FLAG_DOC_HASH_FUNCS) &&
         first == 0 && text[0] == '[' && len > 1 && text[len - 1] == ']')) {
        const char *colon = memchr(text + first + 1, ':', len - first - 1);
        size_t end = colon ? (size_t)(colon - text) + 1 : len;
        emit_token(out, cap, count, first, end, SYN_PREPROCESSOR);
        if (end < len) doc_inline(lang, text, len, end, out, cap, count);
        return 0;
    }
    if ((lang->flags & FLAG_DOC_RST) && starts_with(text, len, first, "..")) {
        const char *dc = NULL;
        size_t k2;
        for (k2 = first + 2; k2 + 1 < len; k2++)
            if (text[k2] == ':' && text[k2 + 1] == ':') { dc = text + k2; break; }
        if (dc || (first + 3 < len && text[first + 3] == '_')) {
            size_t end = dc ? (size_t)(dc - text) + 2 : len;
            emit_token(out, cap, count, first, end, SYN_PREPROCESSOR);
            if (end < len) doc_inline(lang, text, len, end, out, cap, count);
        } else {
            emit_token(out, cap, count, first, len, SYN_COMMENT);
        }
        return 0;
    }
    /* headings */
    {
        char h = (lang->flags & FLAG_DOC_STAR_HEADINGS) ? '*'
               : (lang->flags & FLAG_DOC_EQ_HEADINGS) ? '=' : '#';
        size_t at = (lang->flags & FLAG_DOC_STAR_HEADINGS) ? 0 : first, n = 0;
        while (at + n < len && text[at + n] == h) n++;
        if (n && n <= 6 && (at + n == len || text[at + n] == ' ' || text[at + n] == '\t') &&
            !(h == '*' && at != 0)) {
            emit_token(out, cap, count, at, len, SYN_KEYWORD);
            return 0;
        }
        if ((lang->flags & FLAG_DOC_TEXTILE) && first + 3 < len && text[first] == 'h' &&
            text[first + 1] >= '1' && text[first + 1] <= '6' && text[first + 2] == '.') {
            emit_token(out, cap, count, first, len, SYN_KEYWORD);
            return 0;
        }
    }
    /* setext / rST underlines and horizontal rules */
    if (doc_line_is(text, len, first, '=', 3) || doc_line_is(text, len, first, '-', 3) ||
        doc_line_is(text, len, first, '*', 3) || doc_line_is(text, len, first, '_', 3) ||
        ((lang->flags & FLAG_DOC_RST) &&
         (doc_line_is(text, len, first, '~', 3) || doc_line_is(text, len, first, '^', 3) ||
          doc_line_is(text, len, first, '"', 3) || doc_line_is(text, len, first, '#', 3)))) {
        emit_token(out, cap, count, first, len, SYN_OPERATOR);
        return 0;
    }
    /* block quotes */
    if (text[first] == '>' && !(lang->flags & (FLAG_DOC_ORG | FLAG_DOC_RST))) {
        emit_token(out, cap, count, first, len, SYN_COMMENT);
        return 0;
    }
    /* list markers and task boxes */
    i = first;
    if ((text[i] == '-' || text[i] == '+' || (text[i] == '*' && first > 0) ||
         (text[i] == '*' && !(lang->flags & FLAG_DOC_STAR_HEADINGS)) ||
         ((lang->flags & FLAG_DOC_EQ_HEADINGS) && text[i] == '.')) &&
        i + 1 < len && text[i + 1] == ' ') {
        emit_token(out, cap, count, i, i + 1, SYN_OPERATOR);
        i += 2;
    } else if (isdigit((unsigned char)text[i])) {
        size_t d = i;
        while (d < len && isdigit((unsigned char)text[d])) d++;
        if (d < len && (text[d] == '.' || text[d] == ')') && d + 1 < len && text[d + 1] == ' ') {
            emit_token(out, cap, count, i, d + 1, SYN_OPERATOR);
            i = d + 2;
        }
    }
    if (i > first && i + 2 < len && text[i] == '[' && text[i + 2] == ']' &&
        (text[i + 1] == ' ' || text[i + 1] == 'x' || text[i + 1] == 'X' || text[i + 1] == '-')) {
        emit_token(out, cap, count, i, i + 3, SYN_NUMBER);
        i += 3;
    }
    /* definition-style "term::" (AsciiDoc) */
    doc_inline(lang, text, len, i, out, cap, count);
    return 0;
}

uint8_t syntax_line(int mode, const char *text, size_t len, uint8_t state,
                    SynToken *out, size_t cap, size_t *count) {
    const Language *lang;
    size_t i = 0;
    if (!count) return 0;
    *count = 0;
    if (!text || mode == 0) return 0;
    lang = language_for_mode(mode);
    if (lang->flags & FLAG_PLAIN) return 0;
    if (lang->flags & FLAG_MARKUP) {
        tokenize_markup(lang, text, len, out, cap, count, &state);
        return state;
    }
    if (lang->flags & FLAG_MARKDOWN)
        return tokenize_document(lang, text, len, state, out, cap, count);
    if (!state && tokenize_special_line(lang, text, len, out, cap, count))
        return 0;

    while (i < len) {
        size_t start = i;
        unsigned char c = (unsigned char)text[i];
        int best_block = -1, best_string = -1, best_line = -1;
        size_t best_block_len = 0, best_string_len = 0, best_line_len = 0;
        int j;

        if (state >= 1 && state <= MAX_BLOCK_COMMENTS) {
            const SyntaxPair *pair = &lang->blocks[state - 1];
            if (pair->end) {
                size_t end_len = strlen(pair->end);
                i = scan_until(lang, text, len, i, pair->end, 0);
                if (i >= end_len && starts_with(text, len, i - end_len, pair->end))
                    state = 0;
                emit_token(out, cap, count, start, i, SYN_COMMENT);
                continue;
            }
            state = 0;
        }
        if (state >= 16 && state < 16 + MAX_STRING_PAIRS) {
            const SyntaxPair *pair = &lang->strings[state - 16];
            if (pair->end) {
                size_t end_len = strlen(pair->end);
                i = scan_until(lang, text, len, i, pair->end, 1);
                if (i >= end_len && starts_with(text, len, i - end_len, pair->end))
                    state = 0;
                emit_token(out, cap, count, start, i, SYN_STRING);
                continue;
            }
            state = 0;
        }

        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            i++;
            continue;
        }

        if ((lang->flags & FLAG_PREPROCESSOR) && c == '#' &&
            only_spaces_before(text, i)) {
            emit_token(out, cap, count, i, len, SYN_PREPROCESSOR);
            break;
        }

        for (j = 0; j < MAX_LINE_COMMENTS; j++) {
            const char *comment = lang->line_comments[j];
            size_t n;
            if (!comment) continue;
            if ((lang->flags & FLAG_LINE_COMMENT_AT_START) &&
                !only_spaces_before(text, i))
                continue;
            if (!starts_with(text, len, i, comment) &&
                !((lang->flags & FLAG_CASE_INSENSITIVE) &&
                  starts_with_ci(text, len, i, comment)))
                continue;
            n = strlen(comment);
            if (n && ident_char((unsigned char)comment[n - 1]) &&
                i + n < len && ident_char((unsigned char)text[i + n]))
                continue;
            if (n > best_line_len) {
                best_line = j;
                best_line_len = n;
            }
        }
        for (j = 0; j < MAX_BLOCK_COMMENTS; j++) {
            const SyntaxPair *pair = &lang->blocks[j];
            size_t n;
            if (!pair->start || !pair->end) continue;
            if (!starts_with(text, len, i, pair->start)) continue;
            n = strlen(pair->start);
            if (n > best_block_len) {
                best_block = j;
                best_block_len = n;
            }
        }
        for (j = 0; j < MAX_STRING_PAIRS; j++) {
            const SyntaxPair *pair = &lang->strings[j];
            size_t n;
            if (!pair->start || !pair->end) continue;
            if (!starts_with(text, len, i, pair->start)) continue;
            n = strlen(pair->start);
            if (n > best_string_len) {
                best_string = j;
                best_string_len = n;
            }
        }

        if (best_block >= 0 && best_block_len >= best_line_len &&
            best_block_len >= best_string_len) {
            const SyntaxPair *pair = &lang->blocks[best_block];
            size_t end_len = strlen(pair->end);
            i = scan_until(lang, text, len, i + best_block_len, pair->end, 0);
            if (!(i >= end_len && starts_with(text, len, i - end_len, pair->end)))
                state = (uint8_t)(best_block + 1);
            emit_token(out, cap, count, start, i, SYN_COMMENT);
            continue;
        }
        if (best_line >= 0 && best_line_len >= best_string_len) {
            emit_token(out, cap, count, i, len, SYN_COMMENT);
            break;
        }
        if (best_string >= 0) {
            const SyntaxPair *pair = &lang->strings[best_string];
            size_t end_len = strlen(pair->end);
            int closed;
            i = scan_until(lang, text, len, i + best_string_len, pair->end, 1);
            closed = i >= end_len && starts_with(text, len, i - end_len, pair->end);
            if (!closed && pair_is_multiline(pair))
                state = (uint8_t)(16 + best_string);
            else if (!closed && i > start && text[i - 1] == '\\' &&
                     !(lang->flags & FLAG_NO_ESCAPE))
                state = (uint8_t)(16 + best_string);
            if ((lang->flags & FLAG_JSON) && closed) {
                size_t next = skip_spaces(text, len, i);
                emit_token(out, cap, count, start, i,
                           next < len && text[next] == ':' ? SYN_FUNCTION : SYN_STRING);
            } else {
                emit_token(out, cap, count, start, i, SYN_STRING);
            }
            continue;
        }

        if ((lang->flags & FLAG_CHAR_LITERAL) && c == '\'') {
            size_t j2 = i + 1;
            if (j2 < len && text[j2] == '\\') j2 += 2;
            else if (j2 < len) {
                j2++;
                while (j2 < len && (unsigned char)text[j2] >= 128) j2++;
            }
            if (j2 < len && text[j2] == '\'') {
                emit_token(out, cap, count, i, j2 + 1, SYN_STRING);
                i = j2 + 1;
                continue;
            }
        }

        if ((lang->flags & FLAG_ANNOTATIONS) && c == '@' && i + 1 < len &&
            ident_start((unsigned char)text[i + 1])) {
            i += 2;
            while (i < len && ident_char((unsigned char)text[i])) i++;
            emit_token(out, cap, count, start, i, SYN_PREPROCESSOR);
            continue;
        }
        if ((lang->flags & FLAG_VARIABLES) &&
            (c == '$' || c == '@' || c == '%') && i + 1 < len &&
            (ident_start((unsigned char)text[i + 1]) ||
             isdigit((unsigned char)text[i + 1]) || text[i + 1] == '{' ||
             text[i + 1] == '(')) {
            i++;
            if (i < len && (text[i] == '{' || text[i] == '(')) {
                char close = text[i] == '{' ? '}' : ')';
                i++;
                while (i < len && text[i] != close) i++;
                if (i < len) i++;
            } else {
                while (i < len && ident_char((unsigned char)text[i])) i++;
            }
            emit_token(out, cap, count, start, i, SYN_TYPE);
            continue;
        }
        if (c == '#' && i + 1 < len && ident_start((unsigned char)text[i + 1]) &&
            (lang->flags & FLAG_CSS)) {
            i += 2;
            while (i < len && (ident_char((unsigned char)text[i]) || text[i] == '-')) i++;
            emit_token(out, cap, count, start, i, SYN_TYPE);
            continue;
        }
        if (c == '.' && (lang->flags & FLAG_CSS) && i + 1 < len &&
            ident_start((unsigned char)text[i + 1])) {
            i += 2;
            while (i < len && (ident_char((unsigned char)text[i]) || text[i] == '-')) i++;
            emit_token(out, cap, count, start, i, SYN_TYPE);
            continue;
        }

        if (isdigit(c) || (c == '.' && i + 1 < len &&
                           isdigit((unsigned char)text[i + 1]))) {
            i++;
            while (i < len) {
                unsigned char d = (unsigned char)text[i];
                if (isalnum(d) || d == '_' || d == '.') {
                    i++;
                    continue;
                }
                if ((d == '+' || d == '-') && i > start &&
                    (text[i - 1] == 'e' || text[i - 1] == 'E' ||
                     text[i - 1] == 'p' || text[i - 1] == 'P')) {
                    i++;
                    continue;
                }
                break;
            }
            if ((lang->flags & FLAG_CSS) && i < len && text[i] == '%') i++;
            emit_token(out, cap, count, start, i, SYN_NUMBER);
            continue;
        }

        if (ident_start(c)) {
            size_t word_len, next;
            int kind = SYN_TEXT;
            i++;
            while (i < len) {
                unsigned char d = (unsigned char)text[i];
                if (ident_char(d)) {
                    i++;
                    continue;
                }
                if ((lang->flags & FLAG_HYPHEN_IDENT) && d == '-' &&
                    i + 1 < len && ident_char((unsigned char)text[i + 1])) {
                    i++;
                    continue;
                }
                if ((lang->flags & FLAG_PRIME_IDENT) && d == '\'') {
                    i++;
                    continue;
                }
                break;
            }
            word_len = i - start;
            next = skip_spaces(text, len, i);
            if (word_in(lang, text + start, word_len, lang->keywords) ||
                word_in(lang, text + start, word_len, COMMON_KEYWORDS))
                kind = SYN_KEYWORD;
            else if (word_in(lang, text + start, word_len, lang->types) ||
                     word_in(lang, text + start, word_len, COMMON_TYPES))
                kind = SYN_TYPE;
            else if (word_in(lang, text + start, word_len, lang->constants) ||
                     word_in(lang, text + start, word_len, COMMON_CONSTANTS))
                kind = SYN_NUMBER;
            else if ((lang->flags & FLAG_KEY_VALUE) && next < len &&
                     (text[next] == ':' || text[next] == '=') &&
                     only_spaces_before(text, start))
                kind = SYN_FUNCTION;
            else if ((lang->flags & FLAG_CSS) && next < len && text[next] == ':')
                kind = SYN_FUNCTION;
            else if (next < len && text[next] == '(')
                kind = SYN_FUNCTION;
            else if (start > 0 && text[start - 1] == '.')
                kind = SYN_TYPE;
            else if (isupper(c) && word_len > 1 &&
                     !(lang->flags & (FLAG_KEY_VALUE | FLAG_CSS)))
                kind = SYN_TYPE;
            if (kind != SYN_TEXT)
                emit_token(out, cap, count, start, i, kind);
            continue;
        }

        if (strchr("+-*/%=<>!&|^~?:.,;()[]{}@$#\\", c)) {
            static const char *const operators[] = {
                "...", "..=", "===", "!==", "**=", "//=", "<<=", ">>=",
                "==", "!=", "<=", ">=", "&&", "||", "->", "=>", "::",
                "..", "**", "<<", ">>", "+=", "-=", "*=", "/=", "%=",
                "&=", "|=", "^=", "?.", "??", ":=", "<-", "->>", NULL
            };
            int k;
            i++;
            for (k = 0; operators[k]; k++) {
                if (starts_with(text, len, start, operators[k])) {
                    i = start + strlen(operators[k]);
                    break;
                }
            }
            emit_token(out, cap, count, start, i, SYN_OPERATOR);
            continue;
        }
        i++;
    }
    return state;
}

static void free_language_owned(Language *lang) {
    int i;
    for (i = 0; i < lang->owned_count; i++) free(lang->owned[i]);
    memset(lang, 0, sizeof *lang);
}

static char *own_string(Language *lang, const char *value) {
    char *copy;
    if (lang->owned_count >= MAX_OWNED_STRINGS) return NULL;
    copy = strdup(value ? value : "");
    if (!copy) return NULL;
    lang->owned[lang->owned_count++] = copy;
    return copy;
}

static void set_error(char *error, size_t cap, const char *message) {
    if (error && cap) snprintf(error, cap, "%s", message);
}

static json_object *object_get(json_object *object, const char *key) {
    json_object *value = NULL;
    if (!object || !json_object_object_get_ex(object, key, &value)) return NULL;
    return value;
}

static int valid_text(const char *value, size_t max_len, int allow_space) {
    size_t i, n;
    if (!value) return 0;
    n = strlen(value);
    if (!n || n > max_len) return 0;
    for (i = 0; i < n; i++) {
        unsigned char c = (unsigned char)value[i];
        if (c < 32 || c == 127) return 0;
        if (!allow_space && (c == ' ' || c == '\t')) return 0;
    }
    return 1;
}

static int valid_language_id(const char *value) {
    size_t i, n;
    if (!valid_text(value, 64, 0)) return 0;
    n = strlen(value);
    for (i = 0; i < n; i++) {
        unsigned char c = (unsigned char)value[i];
        if (!(isalnum(c) || c == '-' || c == '_' || c == '+' || c == '#' ||
              c == '.'))
            return 0;
    }
    return isalnum((unsigned char)value[0]);
}

static char *join_string_array(Language *lang, json_object *array,
                               size_t max_items, size_t max_item_len,
                               int strip_dot, int lower_case,
                               char *error, size_t error_cap,
                               const char *field) {
    size_t i, count, total = 1;
    char *joined, *out;
    if (!array) return own_string(lang, "");
    if (!json_object_is_type(array, json_type_array)) {
        char message[96];
        snprintf(message, sizeof message, "%s must be an array of strings", field);
        set_error(error, error_cap, message);
        return NULL;
    }
    count = json_object_array_length(array);
    if (count > max_items) {
        char message[96];
        snprintf(message, sizeof message, "%s has too many entries", field);
        set_error(error, error_cap, message);
        return NULL;
    }
    for (i = 0; i < count; i++) {
        json_object *item = json_object_array_get_idx(array, i);
        const char *value;
        if (!item || !json_object_is_type(item, json_type_string)) {
            char message[96];
            snprintf(message, sizeof message, "%s must contain only strings", field);
            set_error(error, error_cap, message);
            return NULL;
        }
        value = json_object_get_string(item);
        if (strip_dot && value[0] == '.') value++;
        if (!valid_text(value, max_item_len, 0)) {
            char message[96];
            snprintf(message, sizeof message, "%s contains an invalid entry", field);
            set_error(error, error_cap, message);
            return NULL;
        }
        total += strlen(value) + 1;
        if (total > 65536) {
            set_error(error, error_cap, "custom language definition is too large");
            return NULL;
        }
    }
    joined = malloc(total);
    if (!joined || lang->owned_count >= MAX_OWNED_STRINGS) {
        free(joined);
        set_error(error, error_cap, "out of memory");
        return NULL;
    }
    lang->owned[lang->owned_count++] = joined;
    out = joined;
    for (i = 0; i < count; i++) {
        const char *value = json_object_get_string(json_object_array_get_idx(array, i));
        size_t n, k;
        if (strip_dot && value[0] == '.') value++;
        if (i) *out++ = ' ';
        n = strlen(value);
        for (k = 0; k < n; k++)
            out[k] = (char)(lower_case ? ascii_lower((unsigned char)value[k]) : value[k]);
        out += n;
    }
    *out = 0;
    return joined;
}

static int parse_pairs(Language *lang, json_object *array, SyntaxPair *pairs,
                       int max_pairs, const char *field,
                       char *error, size_t error_cap) {
    size_t i, count;
    if (!array) return 0;
    if (!json_object_is_type(array, json_type_array)) {
        char message[96];
        snprintf(message, sizeof message, "%s must be an array", field);
        set_error(error, error_cap, message);
        return -1;
    }
    count = json_object_array_length(array);
    if (count > (size_t)max_pairs) {
        char message[96];
        snprintf(message, sizeof message, "%s has too many entries", field);
        set_error(error, error_cap, message);
        return -1;
    }
    for (i = 0; i < count; i++) {
        json_object *item = json_object_array_get_idx(array, i);
        const char *start = NULL, *end = NULL;
        if (item && json_object_is_type(item, json_type_array) &&
            json_object_array_length(item) == 2) {
            json_object *a = json_object_array_get_idx(item, 0);
            json_object *b = json_object_array_get_idx(item, 1);
            if (a && b && json_object_is_type(a, json_type_string) &&
                json_object_is_type(b, json_type_string)) {
                start = json_object_get_string(a);
                end = json_object_get_string(b);
            }
        } else if (item && json_object_is_type(item, json_type_object)) {
            json_object *a = object_get(item, "start");
            json_object *b = object_get(item, "end");
            if (a && b && json_object_is_type(a, json_type_string) &&
                json_object_is_type(b, json_type_string)) {
                start = json_object_get_string(a);
                end = json_object_get_string(b);
            }
        }
        if (!valid_text(start, 16, 1) || !valid_text(end, 16, 1)) {
            char message[128];
            snprintf(message, sizeof message,
                     "%s entries must be [start, end] string pairs", field);
            set_error(error, error_cap, message);
            return -1;
        }
        pairs[i].start = own_string(lang, start);
        pairs[i].end = own_string(lang, end);
        if (!pairs[i].start || !pairs[i].end) {
            set_error(error, error_cap, "out of memory");
            return -1;
        }
    }
    return 0;
}

static int parse_line_comments(Language *lang, json_object *array,
                               char *error, size_t error_cap) {
    size_t i, count;
    if (!array) return 0;
    if (!json_object_is_type(array, json_type_array)) {
        set_error(error, error_cap, "lineComments must be an array of strings");
        return -1;
    }
    count = json_object_array_length(array);
    if (count > MAX_LINE_COMMENTS) {
        set_error(error, error_cap, "lineComments has too many entries");
        return -1;
    }
    for (i = 0; i < count; i++) {
        json_object *item = json_object_array_get_idx(array, i);
        const char *value = item && json_object_is_type(item, json_type_string)
                                ? json_object_get_string(item) : NULL;
        if (!valid_text(value, 16, 1)) {
            set_error(error, error_cap, "lineComments contains an invalid entry");
            return -1;
        }
        lang->line_comments[i] = own_string(lang, value);
        if (!lang->line_comments[i]) {
            set_error(error, error_cap, "out of memory");
            return -1;
        }
    }
    return 0;
}

static int boolean_field(json_object *root, const char *key, int fallback) {
    json_object *value = object_get(root, key);
    if (!value) return fallback;
    if (json_object_is_type(value, json_type_boolean))
        return json_object_get_boolean(value);
    return fallback;
}

static int custom_mode_for_id(const char *id) {
    unsigned long hash = 2166136261UL;
    const unsigned char *p = (const unsigned char *)id;
    int mode, i;
    while (*p) {
        hash ^= (unsigned long)ascii_lower(*p++);
        hash *= 16777619UL;
    }
    mode = 100000 + (int)(hash % 800000UL);
    for (;;) {
        int collision = 0;
        for (i = 0; i < custom_count; i++)
            if (custom_languages[i].mode == mode &&
                !equal_ci(custom_languages[i].id, id))
                collision = 1;
        if (!collision) return mode;
        mode++;
    }
}

static int parse_custom_language_file(const char *path, Language *lang,
                                      char *error, size_t error_cap) {
    struct stat st;
    json_object *root = NULL;
    json_object *name, *id, *classic;
    const char *name_text, *id_text;
    int rc = -1;

    memset(lang, 0, sizeof *lang);
    if (stat(path, &st) || !S_ISREG(st.st_mode)) {
        set_error(error, error_cap, "custom language file does not exist");
        return -1;
    }
    if (st.st_size <= 0 || st.st_size > 262144) {
        set_error(error, error_cap, "custom language file must be 1 byte to 256 KiB");
        return -1;
    }
    root = json_object_from_file(path);
    if (!root || !json_object_is_type(root, json_type_object)) {
        set_error(error, error_cap, "custom language file is not a JSON object");
        goto done;
    }
    name = object_get(root, "name");
    id = object_get(root, "id");
    name_text = name && json_object_is_type(name, json_type_string)
                    ? json_object_get_string(name) : NULL;
    id_text = id && json_object_is_type(id, json_type_string)
                  ? json_object_get_string(id) : NULL;
    if (!valid_text(name_text, 80, 1)) {
        set_error(error, error_cap, "name must be a non-empty string");
        goto done;
    }
    if (!valid_language_id(id_text)) {
        set_error(error, error_cap, "id must start with a letter or digit and contain only letters, digits, -, _, +, # or .");
        goto done;
    }
    lang->custom = 1;
    lang->mode = custom_mode_for_id(id_text);
    lang->name = own_string(lang, name_text);
    lang->id = own_string(lang, id_text);
    lang->extensions = join_string_array(lang, object_get(root, "extensions"),
                                         128, 64, 1, 1, error, error_cap,
                                         "extensions");
    lang->filenames = join_string_array(lang, object_get(root, "filenames"),
                                        128, 128, 0, 0, error, error_cap,
                                        "filenames");
    lang->keywords = join_string_array(lang, object_get(root, "keywords"),
                                       1024, 64, 0, 0, error, error_cap,
                                       "keywords");
    lang->types = join_string_array(lang, object_get(root, "types"),
                                    512, 64, 0, 0, error, error_cap, "types");
    lang->constants = join_string_array(lang, object_get(root, "constants"),
                                        256, 64, 0, 0, error, error_cap,
                                        "constants");
    if (!lang->name || !lang->id || !lang->extensions || !lang->filenames ||
        !lang->keywords || !lang->types || !lang->constants)
        goto done;
    if (!lang->extensions[0] && !lang->filenames[0]) {
        set_error(error, error_cap, "add at least one extension or filename");
        goto done;
    }
    if (parse_line_comments(lang, object_get(root, "lineComments"),
                            error, error_cap))
        goto done;
    if (parse_pairs(lang, object_get(root, "blockComments"), lang->blocks,
                    MAX_BLOCK_COMMENTS, "blockComments", error, error_cap))
        goto done;
    if (parse_pairs(lang, object_get(root, "strings"), lang->strings,
                    MAX_STRING_PAIRS, "strings", error, error_cap))
        goto done;
    if (!lang->strings[0].start) {
        lang->strings[0].start = own_string(lang, "\"");
        lang->strings[0].end = own_string(lang, "\"");
        lang->strings[1].start = own_string(lang, "'");
        lang->strings[1].end = own_string(lang, "'");
        if (!lang->strings[0].start || !lang->strings[1].start) {
            set_error(error, error_cap, "out of memory");
            goto done;
        }
    }

    if (boolean_field(root, "caseInsensitive", 0)) lang->flags |= FLAG_CASE_INSENSITIVE;
    if (boolean_field(root, "preprocessor", 0)) lang->flags |= FLAG_PREPROCESSOR;
    if (boolean_field(root, "markup", 0)) lang->flags |= FLAG_MARKUP;
    if (boolean_field(root, "keyValue", 0)) lang->flags |= FLAG_KEY_VALUE;
    if (boolean_field(root, "json", 0)) lang->flags |= FLAG_JSON;
    if (boolean_field(root, "css", 0)) lang->flags |= FLAG_CSS;
    if (boolean_field(root, "markdown", 0)) lang->flags |= FLAG_MARKDOWN;
    if (boolean_field(root, "diff", 0)) lang->flags |= FLAG_DIFF;
    if (boolean_field(root, "charLiteral", 0)) lang->flags |= FLAG_CHAR_LITERAL;
    if (boolean_field(root, "variables", 0)) lang->flags |= FLAG_VARIABLES;
    if (boolean_field(root, "annotations", 0)) lang->flags |= FLAG_ANNOTATIONS;
    if (boolean_field(root, "hyphenIdentifiers", 0)) lang->flags |= FLAG_HYPHEN_IDENT;
    if (boolean_field(root, "primeIdentifiers", 0)) lang->flags |= FLAG_PRIME_IDENT;
    if (boolean_field(root, "noEscape", 0)) lang->flags |= FLAG_NO_ESCAPE;
    if (boolean_field(root, "lineCommentAtStart", 0))
        lang->flags |= FLAG_LINE_COMMENT_AT_START;

    classic = object_get(root, "classicLanguage");
    if (classic) {
        static const char *const allowed[] = {
            "c", "cpp", "js", "ts", "python", "rust", "go", "json",
            "shell", "sql", "text", NULL
        };
        const char *value = json_object_is_type(classic, json_type_string)
                                ? json_object_get_string(classic) : NULL;
        int i, ok = 0;
        for (i = 0; allowed[i]; i++)
            if (value && !strcmp(value, allowed[i])) ok = 1;
        if (!ok) {
            set_error(error, error_cap,
                      "classicLanguage must be c, cpp, js, ts, python, rust, go, json, shell, sql or text");
            goto done;
        }
        lang->classic = own_string(lang, value);
        if (!lang->classic) {
            set_error(error, error_cap, "out of memory");
            goto done;
        }
    }
    rc = 0;
done:
    if (root) json_object_put(root);
    if (rc) free_language_owned(lang);
    return rc;
}

int syntax_validate_custom_language(const char *path, char *error, size_t error_cap) {
    Language lang;
    int rc;
    if (error && error_cap) error[0] = 0;
    rc = parse_custom_language_file(path, &lang, error, error_cap);
    if (!rc) free_language_owned(&lang);
    return rc;
}

static int compare_strings(const void *a, const void *b) {
    const char *const *left = a;
    const char *const *right = b;
    return strcmp(*left, *right);
}

int syntax_load_custom_languages(const char *directory, int *invalid_count) {
    DIR *dir;
    struct dirent *entry;
    char **names = NULL;
    size_t count = 0, capacity = 0, i;
    int invalid = 0;

    if (invalid_count) *invalid_count = 0;
    for (i = 0; i < (size_t)custom_count; i++)
        free_language_owned(&custom_languages[i]);
    custom_count = 0;
    if (!directory || !directory[0]) return 0;
    dir = opendir(directory);
    if (!dir) return errno == ENOENT ? 0 : -1;
    while ((entry = readdir(dir)) != NULL) {
        size_t len = strlen(entry->d_name);
        char *copy;
        if (len < 6 || strcasecmp(entry->d_name + len - 5, ".json")) continue;
        if (count == capacity) {
            size_t next = capacity ? capacity * 2 : 16;
            char **grown = realloc(names, next * sizeof *grown);
            if (!grown) break;
            names = grown;
            capacity = next;
        }
        copy = strdup(entry->d_name);
        if (!copy) break;
        names[count++] = copy;
    }
    closedir(dir);
    if (count > 1) qsort(names, count, sizeof *names, compare_strings);

    for (i = 0; i < count; i++) {
        char path[4096];
        Language lang;
        int existing = -1, j;
        if (snprintf(path, sizeof path, "%s/%s", directory, names[i]) >=
            (int)sizeof path) {
            invalid++;
            continue;
        }
        if (parse_custom_language_file(path, &lang, NULL, 0)) {
            invalid++;
            continue;
        }
        for (j = 0; j < custom_count; j++)
            if (equal_ci(custom_languages[j].id, lang.id)) existing = j;
        if (existing >= 0) {
            free_language_owned(&custom_languages[existing]);
            custom_languages[existing] = lang;
        } else if (custom_count < MAX_CUSTOM_LANGUAGES) {
            custom_languages[custom_count++] = lang;
        } else {
            free_language_owned(&lang);
            invalid++;
        }
    }
    for (i = 0; i < count; i++) free(names[i]);
    free(names);
    if (invalid_count) *invalid_count = invalid;
    return custom_count;
}

int syntax_custom_language_directory(char *out, size_t cap) {
    const char *override = getenv("FOLIO_LANGUAGES_DIR");
    const char *xdg = getenv("XDG_CONFIG_HOME");
    const char *home = getenv("HOME");
    int n;
    if (!out || !cap) return -1;
    if (override && override[0])
        n = snprintf(out, cap, "%s", override);
    else if (xdg && xdg[0])
        n = snprintf(out, cap, "%s/folio/languages", xdg);
    else if (home && home[0])
        n = snprintf(out, cap, "%s/.config/folio/languages", home);
    else
        return -1;
    return n < 0 || (size_t)n >= cap ? -1 : 0;
}
