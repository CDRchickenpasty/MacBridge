; ModuleID = '/home/runner/work/MacBridge/MacBridge/tests/programs/agent-g/agent-g-try-catch.m'
source_filename = "/home/runner/work/MacBridge/MacBridge/tests/programs/agent-g/agent-g-try-catch.m"
target datalayout = "e-m:o-p270:32:32-p271:32:32-p272:64:64-i64:64-i128:128-n32:64-S128-Fn32"
target triple = "arm64-apple-macosx11.0.0"

%struct._class_t = type { ptr, ptr, ptr, ptr, ptr }
%struct.__builtin_NSString = type { ptr, ptr, i32 }
%struct._objc_typeinfo = type { ptr, ptr, ptr }

@"OBJC_CLASS_$_NSException" = external global %struct._class_t
@"OBJC_CLASSLIST_REFERENCES_$_" = internal global ptr @"OBJC_CLASS_$_NSException", section "__DATA,__objc_classrefs,regular,no_dead_strip", align 8
@"OBJC_CLASS_$_NSConstantString" = external global %struct._class_t
@.str = private unnamed_addr constant [6 x i8] c"Multi\00", align 1
@_unnamed_nsstring_ = private constant %struct.__builtin_NSString { ptr @"OBJC_CLASS_$_NSConstantString", ptr @.str, i32 5 }, section "__DATA,__objc_stringobj,regular,no_dead_strip", align 8
@.str.1 = private unnamed_addr constant [6 x i8] c"order\00", align 1
@_unnamed_nsstring_.2 = private constant %struct.__builtin_NSString { ptr @"OBJC_CLASS_$_NSConstantString", ptr @.str.1, i32 5 }, section "__DATA,__objc_stringobj,regular,no_dead_strip", align 8
@OBJC_METH_VAR_NAME_ = private unnamed_addr constant [35 x i8] c"exceptionWithName:reason:userInfo:\00", section "__TEXT,__objc_methname,cstring_literals", align 1
@OBJC_SELECTOR_REFERENCES_ = internal externally_initialized global ptr @OBJC_METH_VAR_NAME_, section "__DATA,__objc_selrefs,literal_pointers,no_dead_strip", align 8
@"OBJC_CLASS_$_NSError" = external global %struct._class_t
@"OBJC_CLASSLIST_REFERENCES_$_.3" = internal global ptr @"OBJC_CLASS_$_NSError", section "__DATA,__objc_classrefs,regular,no_dead_strip", align 8
@.str.4 = private unnamed_addr constant [11 x i8] c"TestDomain\00", align 1
@_unnamed_nsstring_.5 = private constant %struct.__builtin_NSString { ptr @"OBJC_CLASS_$_NSConstantString", ptr @.str.4, i32 10 }, section "__DATA,__objc_stringobj,regular,no_dead_strip", align 8
@OBJC_METH_VAR_NAME_.6 = private unnamed_addr constant [31 x i8] c"errorWithDomain:code:userInfo:\00", section "__TEXT,__objc_methname,cstring_literals", align 1
@OBJC_SELECTOR_REFERENCES_.7 = internal externally_initialized global ptr @OBJC_METH_VAR_NAME_.6, section "__DATA,__objc_selrefs,literal_pointers,no_dead_strip", align 8
@.str.8 = private unnamed_addr constant [22 x i8] c"OK agent-g-try-catch\0A\00", align 1
@.str.9 = private unnamed_addr constant [18 x i8] c"FAIL try-catch a=\00", align 1
@.str.10 = private unnamed_addr constant [4 x i8] c" b=\00", align 1
@.str.11 = private unnamed_addr constant [4 x i8] c" c=\00", align 1
@.str.12 = private unnamed_addr constant [4 x i8] c" d=\00", align 1
@OBJC_EHTYPE_id = external global %struct._objc_typeinfo
@objc_ehtype_vtable = external global ptr
@OBJC_CLASS_NAME_ = private unnamed_addr constant [12 x i8] c"NSException\00", section "__TEXT,__objc_classname,cstring_literals", align 1
@"OBJC_EHTYPE_$_NSException" = weak global %struct._objc_typeinfo { ptr getelementptr inbounds (ptr, ptr @objc_ehtype_vtable, i32 2), ptr @OBJC_CLASS_NAME_, ptr @"OBJC_CLASS_$_NSException" }, align 8
@llvm.compiler.used = appending global [7 x ptr] [ptr @"OBJC_CLASSLIST_REFERENCES_$_", ptr @OBJC_METH_VAR_NAME_, ptr @OBJC_SELECTOR_REFERENCES_, ptr @"OBJC_CLASSLIST_REFERENCES_$_.3", ptr @OBJC_METH_VAR_NAME_.6, ptr @OBJC_SELECTOR_REFERENCES_.7, ptr @OBJC_CLASS_NAME_], section "llvm.metadata"

; Function Attrs: noinline optnone
define i32 @main() #0 {
  %1 = alloca ptr, align 8
  %2 = alloca ptr, align 8
  %3 = alloca i32, align 4
  %4 = alloca i32, align 4
  %5 = alloca i32, align 4
  %6 = alloca i32, align 4
  %7 = alloca [2 x i8], align 1
  %8 = alloca [2 x i8], align 1
  %9 = alloca [2 x i8], align 1
  %10 = alloca [3 x i8], align 1
  %11 = load ptr, ptr @"OBJC_CLASSLIST_REFERENCES_$_", align 8
  %12 = load ptr, ptr @OBJC_SELECTOR_REFERENCES_, align 8, !invariant.load !10
  %13 = call ptr @objc_msgSend(ptr noundef %11, ptr noundef %12, ptr noundef @_unnamed_nsstring_, ptr noundef @_unnamed_nsstring_.2, ptr noundef null) #5
  call void asm sideeffect "mov\09fp, fp\09\09// marker for objc_retainAutoreleaseReturnValue", ""()
  %14 = call ptr @llvm.objc.retainAutoreleasedReturnValue(ptr %13) #2
  store ptr %14, ptr %1, align 8
  %15 = load ptr, ptr @"OBJC_CLASSLIST_REFERENCES_$_.3", align 8
  %16 = load ptr, ptr @OBJC_SELECTOR_REFERENCES_.7, align 8, !invariant.load !10
  %17 = call ptr @objc_msgSend(ptr noundef %15, ptr noundef %16, ptr noundef @_unnamed_nsstring_.5, i64 noundef 9, ptr noundef null) #5
  call void asm sideeffect "mov\09fp, fp\09\09// marker for objc_retainAutoreleaseReturnValue", ""()
  %18 = call ptr @llvm.objc.retainAutoreleasedReturnValue(ptr %17) #2
  store ptr %18, ptr %2, align 8
  %19 = call i32 @no_throw() #5
  store i32 %19, ptr %3, align 4
  %20 = load ptr, ptr %1, align 8
  %21 = call i32 @typed_first(ptr noundef %20) #5
  store i32 %21, ptr %4, align 4
  %22 = load ptr, ptr %1, align 8
  %23 = call i32 @id_first(ptr noundef %22) #5
  store i32 %23, ptr %5, align 4
  %24 = load ptr, ptr %2, align 8
  %25 = call i32 @skip_to_id(ptr noundef %24) #5
  store i32 %25, ptr %6, align 4
  %26 = load i32, ptr %3, align 4
  %27 = icmp eq i32 %26, 7
  br i1 %27, label %28, label %38

28:                                               ; preds = %0
  %29 = load i32, ptr %4, align 4
  %30 = icmp eq i32 %29, 1
  br i1 %30, label %31, label %38

31:                                               ; preds = %28
  %32 = load i32, ptr %5, align 4
  %33 = icmp eq i32 %32, 3
  br i1 %33, label %34, label %38

34:                                               ; preds = %31
  %35 = load i32, ptr %6, align 4
  %36 = icmp eq i32 %35, 6
  br i1 %36, label %37, label %38

37:                                               ; preds = %34
  call void @mb_puts(ptr noundef @.str.8) #5
  br label %60

38:                                               ; preds = %34, %31, %28, %0
  call void @mb_puts(ptr noundef @.str.9) #5
  %39 = load i32, ptr %3, align 4
  %40 = add nsw i32 48, %39
  %41 = trunc i32 %40 to i8
  store i8 %41, ptr %7, align 1
  %42 = getelementptr inbounds i8, ptr %7, i64 1
  store i8 0, ptr %42, align 1
  %43 = getelementptr inbounds [2 x i8], ptr %7, i64 0, i64 0
  call void @mb_puts(ptr noundef %43) #5
  call void @mb_puts(ptr noundef @.str.10) #5
  %44 = load i32, ptr %4, align 4
  %45 = add nsw i32 48, %44
  %46 = trunc i32 %45 to i8
  store i8 %46, ptr %8, align 1
  %47 = getelementptr inbounds i8, ptr %8, i64 1
  store i8 0, ptr %47, align 1
  %48 = getelementptr inbounds [2 x i8], ptr %8, i64 0, i64 0
  call void @mb_puts(ptr noundef %48) #5
  call void @mb_puts(ptr noundef @.str.11) #5
  %49 = load i32, ptr %5, align 4
  %50 = add nsw i32 48, %49
  %51 = trunc i32 %50 to i8
  store i8 %51, ptr %9, align 1
  %52 = getelementptr inbounds i8, ptr %9, i64 1
  store i8 0, ptr %52, align 1
  %53 = getelementptr inbounds [2 x i8], ptr %9, i64 0, i64 0
  call void @mb_puts(ptr noundef %53) #5
  call void @mb_puts(ptr noundef @.str.12) #5
  %54 = load i32, ptr %6, align 4
  %55 = add nsw i32 48, %54
  %56 = trunc i32 %55 to i8
  store i8 %56, ptr %10, align 1
  %57 = getelementptr inbounds i8, ptr %10, i64 1
  store i8 10, ptr %57, align 1
  %58 = getelementptr inbounds i8, ptr %10, i64 2
  store i8 0, ptr %58, align 1
  %59 = getelementptr inbounds [3 x i8], ptr %10, i64 0, i64 0
  call void @mb_puts(ptr noundef %59) #5
  call void @mb_exit(i32 noundef 1) #5
  br label %60

60:                                               ; preds = %38, %37
  call void @llvm.objc.storeStrong(ptr %2, ptr null) #2
  call void @llvm.objc.storeStrong(ptr %1, ptr null) #2
  ret i32 0
}

; Function Attrs: nonlazybind
declare ptr @objc_msgSend(ptr, ptr, ...) #1

; Function Attrs: nounwind
declare ptr @llvm.objc.retainAutoreleasedReturnValue(ptr) #2

; Function Attrs: noinline nounwind optnone
define internal i32 @no_throw() #3 {
  %1 = alloca i32, align 4
  %2 = alloca ptr, align 8
  %3 = alloca ptr, align 8
  store i32 0, ptr %1, align 4
  store i32 7, ptr %1, align 4
  br label %4

4:                                                ; preds = %0, %6
  %5 = load i32, ptr %1, align 4
  ret i32 %5

6:                                                ; No predecessors!
  %7 = load ptr, ptr %2, align 8
  %8 = call ptr @objc_begin_catch(ptr %7) #2
  %9 = call ptr @llvm.objc.retain(ptr %8) #2
  store ptr %9, ptr %3, align 8
  %10 = load ptr, ptr %3, align 8
  store i32 0, ptr %1, align 4
  call void @llvm.objc.storeStrong(ptr %3, ptr null) #2
  call void @objc_end_catch() #2
  br label %4
}

; Function Attrs: noinline optnone
define internal i32 @typed_first(ptr noundef %0) #0 personality ptr @__objc_personality_v0 {
  %2 = alloca ptr, align 8
  %3 = alloca i32, align 4
  %4 = alloca ptr, align 8
  %5 = alloca i32, align 4
  %6 = alloca ptr, align 8
  %7 = alloca ptr, align 8
  store ptr null, ptr %2, align 8
  call void @llvm.objc.storeStrong(ptr %2, ptr %0) #2
  store i32 0, ptr %3, align 4
  %8 = load ptr, ptr %2, align 8
  %9 = call ptr @llvm.objc.retainAutorelease(ptr %8) #2
  invoke void @objc_exception_throw(ptr %9) #6
          to label %10 unwind label %11

10:                                               ; preds = %1
  unreachable

11:                                               ; preds = %1
  %12 = landingpad { ptr, i32 }
          catch ptr @"OBJC_EHTYPE_$_NSException"
          catch ptr @OBJC_EHTYPE_id
  %13 = extractvalue { ptr, i32 } %12, 0
  store ptr %13, ptr %4, align 8
  %14 = extractvalue { ptr, i32 } %12, 1
  store i32 %14, ptr %5, align 4
  br label %15

15:                                               ; preds = %11
  %16 = load i32, ptr %5, align 4
  %17 = call i32 @llvm.eh.typeid.for.p0(ptr @"OBJC_EHTYPE_$_NSException") #2
  %18 = icmp eq i32 %16, %17
  br i1 %18, label %22, label %19

19:                                               ; preds = %15
  %20 = call i32 @llvm.eh.typeid.for.p0(ptr @OBJC_EHTYPE_id) #2
  %21 = icmp eq i32 %16, %20
  br i1 %21, label %31, label %38

22:                                               ; preds = %15
  %23 = load ptr, ptr %4, align 8
  %24 = call ptr @objc_begin_catch(ptr %23) #2
  %25 = call ptr @llvm.objc.retain(ptr %24) #2
  store ptr %25, ptr %6, align 8
  %26 = load ptr, ptr %6, align 8
  %27 = load ptr, ptr %2, align 8
  %28 = icmp eq ptr %26, %27
  %29 = zext i1 %28 to i64
  %30 = select i1 %28, i32 1, i32 0
  store i32 %30, ptr %3, align 4
  call void @llvm.objc.storeStrong(ptr %6, ptr null) #2
  call void @objc_end_catch() #2
  br label %36

31:                                               ; preds = %19
  %32 = load ptr, ptr %4, align 8
  %33 = call ptr @objc_begin_catch(ptr %32) #2
  %34 = call ptr @llvm.objc.retain(ptr %33) #2
  store ptr %34, ptr %7, align 8
  %35 = load ptr, ptr %7, align 8
  store i32 2, ptr %3, align 4
  call void @llvm.objc.storeStrong(ptr %7, ptr null) #2
  call void @objc_end_catch() #2
  br label %36

36:                                               ; preds = %31, %22
  %37 = load i32, ptr %3, align 4
  call void @llvm.objc.storeStrong(ptr %2, ptr null) #2
  ret i32 %37

38:                                               ; preds = %19
  %39 = load ptr, ptr %4, align 8
  %40 = load i32, ptr %5, align 4
  %41 = insertvalue { ptr, i32 } poison, ptr %39, 0
  %42 = insertvalue { ptr, i32 } %41, i32 %40, 1
  resume { ptr, i32 } %42
}

; Function Attrs: noinline optnone
define internal i32 @id_first(ptr noundef %0) #0 personality ptr @__objc_personality_v0 {
  %2 = alloca ptr, align 8
  %3 = alloca i32, align 4
  %4 = alloca ptr, align 8
  %5 = alloca i32, align 4
  %6 = alloca ptr, align 8
  %7 = alloca ptr, align 8
  store ptr null, ptr %2, align 8
  call void @llvm.objc.storeStrong(ptr %2, ptr %0) #2
  store i32 0, ptr %3, align 4
  %8 = load ptr, ptr %2, align 8
  %9 = call ptr @llvm.objc.retainAutorelease(ptr %8) #2
  invoke void @objc_exception_throw(ptr %9) #6
          to label %10 unwind label %11

10:                                               ; preds = %1
  unreachable

11:                                               ; preds = %1
  %12 = landingpad { ptr, i32 }
          catch ptr @OBJC_EHTYPE_id
          catch ptr @"OBJC_EHTYPE_$_NSException"
  %13 = extractvalue { ptr, i32 } %12, 0
  store ptr %13, ptr %4, align 8
  %14 = extractvalue { ptr, i32 } %12, 1
  store i32 %14, ptr %5, align 4
  br label %15

15:                                               ; preds = %11
  %16 = load i32, ptr %5, align 4
  %17 = call i32 @llvm.eh.typeid.for.p0(ptr @OBJC_EHTYPE_id) #2
  %18 = icmp eq i32 %16, %17
  br i1 %18, label %22, label %19

19:                                               ; preds = %15
  %20 = call i32 @llvm.eh.typeid.for.p0(ptr @"OBJC_EHTYPE_$_NSException") #2
  %21 = icmp eq i32 %16, %20
  br i1 %21, label %31, label %38

22:                                               ; preds = %15
  %23 = load ptr, ptr %4, align 8
  %24 = call ptr @objc_begin_catch(ptr %23) #2
  %25 = call ptr @llvm.objc.retain(ptr %24) #2
  store ptr %25, ptr %6, align 8
  %26 = load ptr, ptr %6, align 8
  %27 = load ptr, ptr %2, align 8
  %28 = icmp eq ptr %26, %27
  %29 = zext i1 %28 to i64
  %30 = select i1 %28, i32 3, i32 0
  store i32 %30, ptr %3, align 4
  call void @llvm.objc.storeStrong(ptr %6, ptr null) #2
  call void @objc_end_catch() #2
  br label %36

31:                                               ; preds = %19
  %32 = load ptr, ptr %4, align 8
  %33 = call ptr @objc_begin_catch(ptr %32) #2
  %34 = call ptr @llvm.objc.retain(ptr %33) #2
  store ptr %34, ptr %7, align 8
  %35 = load ptr, ptr %7, align 8
  store i32 4, ptr %3, align 4
  call void @llvm.objc.storeStrong(ptr %7, ptr null) #2
  call void @objc_end_catch() #2
  br label %36

36:                                               ; preds = %31, %22
  %37 = load i32, ptr %3, align 4
  call void @llvm.objc.storeStrong(ptr %2, ptr null) #2
  ret i32 %37

38:                                               ; preds = %19
  %39 = load ptr, ptr %4, align 8
  %40 = load i32, ptr %5, align 4
  %41 = insertvalue { ptr, i32 } poison, ptr %39, 0
  %42 = insertvalue { ptr, i32 } %41, i32 %40, 1
  resume { ptr, i32 } %42
}

; Function Attrs: noinline optnone
define internal i32 @skip_to_id(ptr noundef %0) #0 personality ptr @__objc_personality_v0 {
  %2 = alloca ptr, align 8
  %3 = alloca i32, align 4
  %4 = alloca ptr, align 8
  %5 = alloca i32, align 4
  %6 = alloca ptr, align 8
  %7 = alloca ptr, align 8
  store ptr null, ptr %2, align 8
  call void @llvm.objc.storeStrong(ptr %2, ptr %0) #2
  store i32 0, ptr %3, align 4
  %8 = load ptr, ptr %2, align 8
  %9 = call ptr @llvm.objc.retainAutorelease(ptr %8) #2
  invoke void @objc_exception_throw(ptr %9) #6
          to label %10 unwind label %11

10:                                               ; preds = %1
  unreachable

11:                                               ; preds = %1
  %12 = landingpad { ptr, i32 }
          catch ptr @"OBJC_EHTYPE_$_NSException"
          catch ptr @OBJC_EHTYPE_id
  %13 = extractvalue { ptr, i32 } %12, 0
  store ptr %13, ptr %4, align 8
  %14 = extractvalue { ptr, i32 } %12, 1
  store i32 %14, ptr %5, align 4
  br label %15

15:                                               ; preds = %11
  %16 = load i32, ptr %5, align 4
  %17 = call i32 @llvm.eh.typeid.for.p0(ptr @"OBJC_EHTYPE_$_NSException") #2
  %18 = icmp eq i32 %16, %17
  br i1 %18, label %22, label %19

19:                                               ; preds = %15
  %20 = call i32 @llvm.eh.typeid.for.p0(ptr @OBJC_EHTYPE_id) #2
  %21 = icmp eq i32 %16, %20
  br i1 %21, label %27, label %38

22:                                               ; preds = %15
  %23 = load ptr, ptr %4, align 8
  %24 = call ptr @objc_begin_catch(ptr %23) #2
  %25 = call ptr @llvm.objc.retain(ptr %24) #2
  store ptr %25, ptr %6, align 8
  %26 = load ptr, ptr %6, align 8
  store i32 5, ptr %3, align 4
  call void @llvm.objc.storeStrong(ptr %6, ptr null) #2
  call void @objc_end_catch() #2
  br label %36

27:                                               ; preds = %19
  %28 = load ptr, ptr %4, align 8
  %29 = call ptr @objc_begin_catch(ptr %28) #2
  %30 = call ptr @llvm.objc.retain(ptr %29) #2
  store ptr %30, ptr %7, align 8
  %31 = load ptr, ptr %7, align 8
  %32 = load ptr, ptr %2, align 8
  %33 = icmp eq ptr %31, %32
  %34 = zext i1 %33 to i64
  %35 = select i1 %33, i32 6, i32 0
  store i32 %35, ptr %3, align 4
  call void @llvm.objc.storeStrong(ptr %7, ptr null) #2
  call void @objc_end_catch() #2
  br label %36

36:                                               ; preds = %27, %22
  %37 = load i32, ptr %3, align 4
  call void @llvm.objc.storeStrong(ptr %2, ptr null) #2
  ret i32 %37

38:                                               ; preds = %19
  %39 = load ptr, ptr %4, align 8
  %40 = load i32, ptr %5, align 4
  %41 = insertvalue { ptr, i32 } poison, ptr %39, 0
  %42 = insertvalue { ptr, i32 } %41, i32 %40, 1
  resume { ptr, i32 } %42
}

; Function Attrs: noinline optnone
define internal void @mb_puts(ptr noundef %0) #0 {
  %2 = alloca ptr, align 8
  store ptr %0, ptr %2, align 8
  %3 = load ptr, ptr %2, align 8
  %4 = load ptr, ptr %2, align 8
  %5 = call i64 @mb_strlen(ptr noundef %4) #5
  call void @mb_write(ptr noundef %3, i64 noundef %5) #5
  ret void
}

; Function Attrs: noinline nounwind optnone
define internal void @mb_exit(i32 noundef %0) #3 {
  %2 = alloca i32, align 4
  store i32 %0, ptr %2, align 4
  %3 = load i32, ptr %2, align 4
  %4 = sext i32 %3 to i64
  %5 = call i64 @mb_syscall(i64 noundef 1, i64 noundef %4, i64 noundef 0, i64 noundef 0) #5
  br label %6

6:                                                ; preds = %6, %1
  br label %6
}

; Function Attrs: nounwind
declare void @llvm.objc.storeStrong(ptr, ptr) #2

declare ptr @objc_begin_catch(ptr)

declare void @objc_end_catch()

declare void @objc_exception_rethrow()

; Function Attrs: nounwind
declare ptr @llvm.objc.retain(ptr returned) #2

; Function Attrs: nounwind
declare ptr @llvm.objc.retainAutorelease(ptr returned) #2

declare void @objc_exception_throw(ptr)

declare i32 @__objc_personality_v0(...)

; Function Attrs: nounwind memory(none)
declare i32 @llvm.eh.typeid.for.p0(ptr) #4

; Function Attrs: noinline optnone
define internal void @mb_write(ptr noundef %0, i64 noundef %1) #0 {
  %3 = alloca ptr, align 8
  %4 = alloca i64, align 8
  store ptr %0, ptr %3, align 8
  store i64 %1, ptr %4, align 8
  %5 = load ptr, ptr %3, align 8
  %6 = ptrtoint ptr %5 to i64
  %7 = load i64, ptr %4, align 8
  %8 = call i64 @mb_syscall(i64 noundef 4, i64 noundef 1, i64 noundef %6, i64 noundef %7) #5
  ret void
}

; Function Attrs: noinline nounwind optnone
define internal i64 @mb_strlen(ptr noundef %0) #3 {
  %2 = alloca ptr, align 8
  %3 = alloca i64, align 8
  store ptr %0, ptr %2, align 8
  store i64 0, ptr %3, align 8
  br label %4

4:                                                ; preds = %10, %1
  %5 = load ptr, ptr %2, align 8
  %6 = load i64, ptr %3, align 8
  %7 = getelementptr inbounds nuw i8, ptr %5, i64 %6
  %8 = load i8, ptr %7, align 1
  %9 = icmp ne i8 %8, 0
  br i1 %9, label %10, label %13

10:                                               ; preds = %4
  %11 = load i64, ptr %3, align 8
  %12 = add i64 %11, 1
  store i64 %12, ptr %3, align 8
  br label %4, !llvm.loop !11

13:                                               ; preds = %4
  %14 = load i64, ptr %3, align 8
  ret i64 %14
}

; Function Attrs: noinline nounwind optnone
define internal i64 @mb_syscall(i64 noundef %0, i64 noundef %1, i64 noundef %2, i64 noundef %3) #3 {
  %5 = alloca i64, align 8
  %6 = alloca i64, align 8
  %7 = alloca i64, align 8
  %8 = alloca i64, align 8
  %9 = alloca i64, align 8
  %10 = alloca i64, align 8
  %11 = alloca i64, align 8
  %12 = alloca i64, align 8
  store i64 %0, ptr %5, align 8
  store i64 %1, ptr %6, align 8
  store i64 %2, ptr %7, align 8
  store i64 %3, ptr %8, align 8
  %13 = load i64, ptr %5, align 8
  %14 = or i64 33554432, %13
  store i64 %14, ptr %9, align 8
  %15 = load i64, ptr %6, align 8
  store i64 %15, ptr %10, align 8
  %16 = load i64, ptr %7, align 8
  store i64 %16, ptr %11, align 8
  %17 = load i64, ptr %8, align 8
  store i64 %17, ptr %12, align 8
  %18 = load i64, ptr %10, align 8
  %19 = load i64, ptr %9, align 8
  %20 = load i64, ptr %11, align 8
  %21 = load i64, ptr %12, align 8
  %22 = call i64 asm sideeffect "svc #0x80", "={x0},{x16},{x1},{x2},{x0},~{memory},~{cc}"(i64 %19, i64 %20, i64 %21, i64 %18) #2, !srcloc !13
  store i64 %22, ptr %10, align 8
  %23 = load i64, ptr %10, align 8
  ret i64 %23
}

attributes #0 = { noinline optnone "frame-pointer"="non-leaf" "no-builtins" "no-trapping-math"="true" "stack-protector-buffer-size"="8" "target-cpu"="apple-m1" "target-features"="+aes,+altnzcv,+ccdp,+ccidx,+ccpp,+complxnum,+crc,+dit,+dotprod,+flagm,+fp-armv8,+fp16fml,+fptoint,+fullfp16,+jsconv,+lse,+neon,+pauth,+perfmon,+predres,+ras,+rcpc,+rdm,+sb,+sha2,+sha3,+specrestrict,+ssbs,+v8.1a,+v8.2a,+v8.3a,+v8.4a,+v8a" }
attributes #1 = { nonlazybind }
attributes #2 = { nounwind }
attributes #3 = { noinline nounwind optnone "frame-pointer"="non-leaf" "no-builtins" "no-trapping-math"="true" "stack-protector-buffer-size"="8" "target-cpu"="apple-m1" "target-features"="+aes,+altnzcv,+ccdp,+ccidx,+ccpp,+complxnum,+crc,+dit,+dotprod,+flagm,+fp-armv8,+fp16fml,+fptoint,+fullfp16,+jsconv,+lse,+neon,+pauth,+perfmon,+predres,+ras,+rcpc,+rdm,+sb,+sha2,+sha3,+specrestrict,+ssbs,+v8.1a,+v8.2a,+v8.3a,+v8.4a,+v8a" }
attributes #4 = { nounwind memory(none) }
attributes #5 = { nobuiltin "no-builtins" }
attributes #6 = { noreturn }

!llvm.module.flags = !{!0, !1, !2, !3, !4, !5, !6, !7, !8}
!llvm.ident = !{!9}

!0 = !{i32 1, !"Objective-C Version", i32 2}
!1 = !{i32 1, !"Objective-C Image Info Version", i32 0}
!2 = !{i32 1, !"Objective-C Image Info Section", !"__DATA,__objc_imageinfo,regular,no_dead_strip"}
!3 = !{i32 1, !"Objective-C Garbage Collection", i8 0}
!4 = !{i32 1, !"Objective-C Class Properties", i32 64}
!5 = !{i32 1, !"Objective-C Enforce ClassRO Pointer Signing", i8 0}
!6 = !{i32 1, !"wchar_size", i32 4}
!7 = !{i32 8, !"PIC Level", i32 2}
!8 = !{i32 7, !"frame-pointer", i32 1}
!9 = !{!"Ubuntu clang version 21.1.8 (6ubuntu1)"}
!10 = !{}
!11 = distinct !{!11, !12}
!12 = !{!"llvm.loop.mustprogress"}
!13 = !{i64 27534}
