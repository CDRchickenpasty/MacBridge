; ModuleID = '/home/runner/work/MacBridge/MacBridge/tests/programs/agent-g/agent-g-throw-single.m'
source_filename = "/home/runner/work/MacBridge/MacBridge/tests/programs/agent-g/agent-g-throw-single.m"
target datalayout = "e-m:o-p270:32:32-p271:32:32-p272:64:64-i64:64-i128:128-n32:64-S128-Fn32"
target triple = "arm64-apple-macosx11.0.0"

%struct._class_t = type { ptr, ptr, ptr, ptr, ptr }
%struct.__builtin_NSString = type { ptr, ptr, i32 }
%struct._objc_typeinfo = type { ptr, ptr, ptr }

@"OBJC_CLASS_$_NSException" = external global %struct._class_t
@"OBJC_CLASSLIST_REFERENCES_$_" = internal global ptr @"OBJC_CLASS_$_NSException", section "__DATA,__objc_classrefs,regular,no_dead_strip", align 8
@"OBJC_CLASS_$_NSConstantString" = external global %struct._class_t
@.str = private unnamed_addr constant [7 x i8] c"Single\00", align 1
@_unnamed_nsstring_ = private constant %struct.__builtin_NSString { ptr @"OBJC_CLASS_$_NSConstantString", ptr @.str, i32 6 }, section "__DATA,__objc_stringobj,regular,no_dead_strip", align 8
@.str.1 = private unnamed_addr constant [11 x i8] c"same-frame\00", align 1
@_unnamed_nsstring_.2 = private constant %struct.__builtin_NSString { ptr @"OBJC_CLASS_$_NSConstantString", ptr @.str.1, i32 10 }, section "__DATA,__objc_stringobj,regular,no_dead_strip", align 8
@OBJC_METH_VAR_NAME_ = private unnamed_addr constant [35 x i8] c"exceptionWithName:reason:userInfo:\00", section "__TEXT,__objc_methname,cstring_literals", align 1
@OBJC_SELECTOR_REFERENCES_ = internal externally_initialized global ptr @OBJC_METH_VAR_NAME_, section "__DATA,__objc_selrefs,literal_pointers,no_dead_strip", align 8
@OBJC_EHTYPE_id = external global %struct._objc_typeinfo
@.str.3 = private unnamed_addr constant [25 x i8] c"OK agent-g-throw-single\0A\00", align 1
@.str.4 = private unnamed_addr constant [13 x i8] c"throw-single\00", align 1
@.str.5 = private unnamed_addr constant [6 x i8] c"FAIL \00", align 1
@.str.6 = private unnamed_addr constant [2 x i8] c" \00", align 1
@llvm.compiler.used = appending global [3 x ptr] [ptr @"OBJC_CLASSLIST_REFERENCES_$_", ptr @OBJC_METH_VAR_NAME_, ptr @OBJC_SELECTOR_REFERENCES_], section "llvm.metadata"

; Function Attrs: noinline optnone
define i32 @main() #0 personality ptr @__objc_personality_v0 {
  %1 = alloca i32, align 4
  %2 = alloca ptr, align 8
  %3 = alloca ptr, align 8
  %4 = alloca i32, align 4
  %5 = alloca ptr, align 8
  store i32 0, ptr %1, align 4
  %6 = load ptr, ptr @"OBJC_CLASSLIST_REFERENCES_$_", align 8
  %7 = load ptr, ptr @OBJC_SELECTOR_REFERENCES_, align 8, !invariant.load !10
  %8 = call ptr @objc_msgSend(ptr noundef %6, ptr noundef %7, ptr noundef @_unnamed_nsstring_, ptr noundef @_unnamed_nsstring_.2, ptr noundef null) #5
  call void asm sideeffect "mov\09fp, fp\09\09// marker for objc_retainAutoreleaseReturnValue", ""()
  %9 = call ptr @llvm.objc.retainAutoreleasedReturnValue(ptr %8) #2
  store ptr %9, ptr %2, align 8
  %10 = load ptr, ptr %2, align 8
  %11 = call ptr @llvm.objc.retainAutorelease(ptr %10) #2
  invoke void @objc_exception_throw(ptr %11) #6
          to label %12 unwind label %13

12:                                               ; preds = %0
  unreachable

13:                                               ; preds = %0
  %14 = landingpad { ptr, i32 }
          catch ptr @OBJC_EHTYPE_id
  %15 = extractvalue { ptr, i32 } %14, 0
  store ptr %15, ptr %3, align 8
  %16 = extractvalue { ptr, i32 } %14, 1
  store i32 %16, ptr %4, align 4
  br label %17

17:                                               ; preds = %13
  %18 = load i32, ptr %4, align 4
  %19 = call i32 @llvm.eh.typeid.for.p0(ptr @OBJC_EHTYPE_id) #2
  %20 = icmp eq i32 %18, %19
  br i1 %20, label %21, label %35

21:                                               ; preds = %17
  %22 = load ptr, ptr %3, align 8
  %23 = call ptr @objc_begin_catch(ptr %22) #2
  %24 = call ptr @llvm.objc.retain(ptr %23) #2
  store ptr %24, ptr %5, align 8
  %25 = load ptr, ptr %5, align 8
  %26 = load ptr, ptr %2, align 8
  %27 = icmp eq ptr %25, %26
  %28 = zext i1 %27 to i32
  store i32 %28, ptr %1, align 4
  call void @llvm.objc.storeStrong(ptr %5, ptr null) #2
  call void @objc_end_catch() #2
  br label %29

29:                                               ; preds = %21
  %30 = load i32, ptr %1, align 4
  %31 = icmp ne i32 %30, 0
  br i1 %31, label %32, label %33

32:                                               ; preds = %29
  call void @mb_puts(ptr noundef @.str.3) #5
  br label %34

33:                                               ; preds = %29
  call void @mb_fail(ptr noundef @.str.4, i32 noundef 1) #5
  br label %34

34:                                               ; preds = %33, %32
  call void @llvm.objc.storeStrong(ptr %2, ptr null) #2
  ret i32 0

35:                                               ; preds = %17
  %36 = load ptr, ptr %3, align 8
  %37 = load i32, ptr %4, align 4
  %38 = insertvalue { ptr, i32 } poison, ptr %36, 0
  %39 = insertvalue { ptr, i32 } %38, i32 %37, 1
  resume { ptr, i32 } %39
}

; Function Attrs: nonlazybind
declare ptr @objc_msgSend(ptr, ptr, ...) #1

; Function Attrs: nounwind
declare ptr @llvm.objc.retainAutoreleasedReturnValue(ptr) #2

declare ptr @objc_begin_catch(ptr)

declare void @objc_end_catch()

declare void @objc_exception_rethrow()

; Function Attrs: nounwind
declare ptr @llvm.objc.retainAutorelease(ptr returned) #2

declare void @objc_exception_throw(ptr)

declare i32 @__objc_personality_v0(...)

; Function Attrs: nounwind memory(none)
declare i32 @llvm.eh.typeid.for.p0(ptr) #3

; Function Attrs: nounwind
declare ptr @llvm.objc.retain(ptr returned) #2

; Function Attrs: nounwind
declare void @llvm.objc.storeStrong(ptr, ptr) #2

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

; Function Attrs: noinline optnone
define internal void @mb_fail(ptr noundef %0, i32 noundef %1) #0 {
  %3 = alloca ptr, align 8
  %4 = alloca i32, align 4
  %5 = alloca [2 x i8], align 1
  %6 = alloca [3 x i8], align 1
  store ptr %0, ptr %3, align 8
  store i32 %1, ptr %4, align 4
  call void @mb_puts(ptr noundef @.str.5) #5
  %7 = load ptr, ptr %3, align 8
  call void @mb_puts(ptr noundef %7) #5
  call void @mb_puts(ptr noundef @.str.6) #5
  %8 = load i32, ptr %4, align 4
  %9 = icmp sge i32 %8, 10
  br i1 %9, label %10, label %17

10:                                               ; preds = %2
  %11 = load i32, ptr %4, align 4
  %12 = sdiv i32 %11, 10
  %13 = add nsw i32 48, %12
  %14 = trunc i32 %13 to i8
  store i8 %14, ptr %5, align 1
  %15 = getelementptr inbounds i8, ptr %5, i64 1
  store i8 0, ptr %15, align 1
  %16 = getelementptr inbounds [2 x i8], ptr %5, i64 0, i64 0
  call void @mb_puts(ptr noundef %16) #5
  br label %17

17:                                               ; preds = %10, %2
  %18 = load i32, ptr %4, align 4
  %19 = srem i32 %18, 10
  %20 = add nsw i32 48, %19
  %21 = trunc i32 %20 to i8
  store i8 %21, ptr %6, align 1
  %22 = getelementptr inbounds i8, ptr %6, i64 1
  store i8 10, ptr %22, align 1
  %23 = getelementptr inbounds i8, ptr %6, i64 2
  store i8 0, ptr %23, align 1
  %24 = getelementptr inbounds [3 x i8], ptr %6, i64 0, i64 0
  call void @mb_puts(ptr noundef %24) #5
  %25 = load i32, ptr %4, align 4
  call void @mb_exit(i32 noundef %25) #5
  ret void
}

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
define internal i64 @mb_strlen(ptr noundef %0) #4 {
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
define internal i64 @mb_syscall(i64 noundef %0, i64 noundef %1, i64 noundef %2, i64 noundef %3) #4 {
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

; Function Attrs: noinline nounwind optnone
define internal void @mb_exit(i32 noundef %0) #4 {
  %2 = alloca i32, align 4
  store i32 %0, ptr %2, align 4
  %3 = load i32, ptr %2, align 4
  %4 = sext i32 %3 to i64
  %5 = call i64 @mb_syscall(i64 noundef 1, i64 noundef %4, i64 noundef 0, i64 noundef 0) #5
  br label %6

6:                                                ; preds = %6, %1
  br label %6
}

attributes #0 = { noinline optnone "frame-pointer"="non-leaf" "no-builtins" "no-trapping-math"="true" "stack-protector-buffer-size"="8" "target-cpu"="apple-m1" "target-features"="+aes,+altnzcv,+ccdp,+ccidx,+ccpp,+complxnum,+crc,+dit,+dotprod,+flagm,+fp-armv8,+fp16fml,+fptoint,+fullfp16,+jsconv,+lse,+neon,+pauth,+perfmon,+predres,+ras,+rcpc,+rdm,+sb,+sha2,+sha3,+specrestrict,+ssbs,+v8.1a,+v8.2a,+v8.3a,+v8.4a,+v8a" }
attributes #1 = { nonlazybind }
attributes #2 = { nounwind }
attributes #3 = { nounwind memory(none) }
attributes #4 = { noinline nounwind optnone "frame-pointer"="non-leaf" "no-builtins" "no-trapping-math"="true" "stack-protector-buffer-size"="8" "target-cpu"="apple-m1" "target-features"="+aes,+altnzcv,+ccdp,+ccidx,+ccpp,+complxnum,+crc,+dit,+dotprod,+flagm,+fp-armv8,+fp16fml,+fptoint,+fullfp16,+jsconv,+lse,+neon,+pauth,+perfmon,+predres,+ras,+rcpc,+rdm,+sb,+sha2,+sha3,+specrestrict,+ssbs,+v8.1a,+v8.2a,+v8.3a,+v8.4a,+v8a" }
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
!13 = !{i64 26120}
